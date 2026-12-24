// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme
import "winget.js" as W

// "Get apps": winget, simply. A start page of well-known apps by category;
// search; pick an app to see its publisher, description, homepage and
// licence; Install with progress. What is installed is read once per open
// (`winget list`, at the first search or pick) and matched by winget id;
// an app installed some other way is found in the Start menu's list (apps/1)
// by its name and publisher. Results say "Installed" or "Update available"
// (winget's own column, or a newer version than the installed one), and
// the button becomes Open or Update. Categories come from the tags in
// winget's manifests (and a local word table). Icons: the installed app's
// own (the Start menu's), else a letter tile.
// Nothing is fetched from anywhere but winget itself: no favicons from the
// publishers' sites (the net gate lets QML reach only hosts a manifest
// names, and each lookup would tell a publisher's site who browses for its
// app - docs/privacy.md), and winget has no pictures or screenshots, so
// there are none.
// Only the winget source: the Store source first asks for its terms, and
// terms are accepted by the user only - never by the shell (the panel says
// so and opens a terminal where they can answer winget themselves).
// Installing accepts the app's own licence, which the panel shows next to
// the button.
Rectangle {
    id: root
    // At least the results' 300 px beside a readable picked app.
    implicitWidth: 300 + 12 + 280 + 32

    property string pluginId
    // Esc that nothing inside took (a field, a menu, a dialog): the panel
    // closes and the keyboard goes back to where it was opened from.
    Keys.onEscapePressed: event => {
        if (root.pluginId !== "") {
            Shell.closePanel(root.pluginId)
            event.accepted = true
        }
    }
    property var settings: ({})

    property bool onWindows: Shell.platform === "windows"
    // The program; tests put a made-up winget here.
    property string winget: "winget"
    property var results: []
    property var picked: null       // { name, id, version } from the results or the start page
    property var info: null         // details(), once read
    property string phase: "idle"   // idle, searching, reading, installing, installed, failed, terms
    property string message: ""
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: if (message !== "") Accessible.announce(message)
    property string progress: ""
    property int runId: 0
    property string runKind: ""
    property var out: []
    property bool searched: false

    // What is installed (`winget list`), by lower-case id; read once.
    property var installedMap: ({})
    property string installedState: "unread" // unread, reading, read, failed
    property int listRunId: 0
    property var listOut: []
    // The Start menu's apps ({ appId, name, iconUrl }), from apps/1 when a
    // provider offers it: apps installed outside winget, and their icons.
    readonly property var appsService: onWindows ? Services.get("apps", 1, ["installed"], root) : null
    property var startApps: []
    function rebuildStartApps() {
        const list = []
        for (let i = 0; i < startRows.count; ++i) {
            const r = startRows.objectAt(i)
            if (r && r.name)
                list.push({ appId: String(r.appId || ""), name: String(r.name), iconUrl: String(r.iconUrl || "") })
        }
        startApps = list
    }
    Instantiator {
        id: startRows
        model: root.appsService ? root.appsService.installed : null
        delegate: QtObject {
            required property var appId
            required property var name
            required property var iconUrl
            // A replica's rows arrive empty and fill in later.
            readonly property var signature: [appId, name, iconUrl]
            onSignatureChanged: Qt.callLater(root.rebuildStartApps)
        }
        onObjectAdded: Qt.callLater(root.rebuildStartApps)
        onObjectRemoved: Qt.callLater(root.rebuildStartApps)
    }
    // Tags learned from `winget show` this session, by lower-case id.
    property var knownTags: ({})

    // The start page's category and the results' filter ("" = all).
    property string startCategory: W.categories[0]
    property string category: ""
    readonly property var categories: W.categories
    readonly property var shownResults: category === "" ? results
                                                         : results.filter(a => categoryOf(a) === category)
    readonly property string pickedMark: picked ? markOf(picked) : ""

    color: Theme.colors.background

    function categoryLabel(key) {
        switch (key) {
        case "browsers": return qsTr("Browsers")
        case "communication": return qsTr("Communication")
        case "development": return qsTr("Development")
        case "games": return qsTr("Games")
        case "graphics": return qsTr("Graphics")
        case "media": return qsTr("Media")
        case "office": return qsTr("Office")
        case "security": return qsTr("Security")
        case "utilities": return qsTr("Utilities")
        }
        return qsTr("Other")
    }
    function categoryOf(app) {
        return app ? W.categoryOf(app, knownTags[String(app.id).toLowerCase()] || []) : ""
    }
    function popularIn(key) {
        return W.popularIn(key)
    }
    // The publisher, when `winget show` said it for this app.
    function publisherOf(app) {
        return app && info && String(info.id).toLowerCase() === String(app.id).toLowerCase() ? info.publisher : ""
    }
    // What is known of an installed app: { name, version, available, appId,
    // iconUrl, via } - via "winget" (by id, `winget list`) or "start" (by
    // name in the Start menu's list: no version, no update). null if none.
    function installedOf(app) {
        if (!app)
            return null
        const key = String(app.id).toLowerCase()
        const w = installedMap[key]
        const s = W.matchStart(startApps, w || app, publisherOf(app))
        if (w) {
            // winget's "Available" column, else a newer version this panel
            // has seen (the search result's, or the one `winget show` read).
            let available = w.available
            if (!available) {
                const seen = info && String(info.id).toLowerCase() === key && info.version ? info.version : app.version
                if (W.isNewer(seen, w.version))
                    available = seen
            }
            return { name: w.name, version: w.version, available: available, appId: s ? s.appId : "",
                     iconUrl: s ? s.iconUrl : "", via: "winget" }
        }
        return s ? { name: s.name, version: "", available: "", appId: s.appId, iconUrl: s.iconUrl, via: "start" } : null
    }
    // "", "installed" or "update".
    function markOf(app) {
        const i = installedOf(app)
        return !i ? "" : (i.available ? "update" : "installed")
    }
    // The mark in words, for the label and for Narrator.
    function markText(app) {
        const i = installedOf(app)
        return !i ? "" : i.available ? qsTr("Update available: %1").arg(i.available) : qsTr("Installed")
    }
    // An app's picture: the installed app's own icon, else "" (then a
    // letter tile).
    function iconFor(app) {
        const have = app ? installedOf(app) : null
        return have && have.iconUrl ? have.iconUrl : ""
    }
    function letterOf(app) {
        return W.letterOf(app)
    }

    // A link from a package's manifest (the publisher wrote it): shown and
    // opened only as a web address, and escaped for the label's markup -
    // never a file:, a program or another scheme handed to the system.
    function webLink(url, label) {
        const u = String(url || "").trim()
        if (!/^https?:\/\/[^\s"<>]+$/i.test(u))
            return ""
        const esc = t => String(t).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;")
        return "<a href=\"" + esc(u) + "\">" + esc(label || u) + "</a>"
    }
    function openWebLink(link) {
        if (/^https?:\/\//i.test(String(link)))
            Qt.openUrlExternally(link)
    }

    // winget with its arguments, as a line of PowerShell (sh elsewhere).
    function wg(args) {
        return (Shell.platform === "windows" ? "& " : "") + W.quote(winget) + " " + args
    }
    function run(kind, script) {
        if (runId > 0)
            cmd.stop(runId)
        out = []
        runKind = kind
        runId = cmd.runScript(script)
        if (runId === 0) {
            phase = "failed"
            message = qsTr("winget could not be started")
        }
    }
    // What is installed, once per open (again after an install or update).
    function loadInstalled(again) {
        if (!onWindows || listRunId > 0 || (installedState !== "unread" && !again))
            return
        listOut = []
        installedState = "reading"
        listRunId = listCmd.runScript(wg("list --source winget"))
        if (listRunId === 0)
            installedState = "failed"
    }
    function search() {
        const q = field.text.trim()
        if (!q || !onWindows)
            return
        picked = null
        info = null
        results = []
        searched = true
        phase = "searching"
        message = ""
        loadInstalled(false)
        run("search", wg("search " + W.quote(q) + " --source winget"))
    }
    function pick(app) {
        if (!onWindows)
            return
        picked = app
        info = null
        phase = "reading"
        message = ""
        progress = ""
        loadInstalled(false)
        run("show", wg("show --id " + W.quote(app.id) + " --exact --source winget"))
    }
    function install() {
        if (!picked)
            return
        phase = "installing"
        progress = qsTr("Starting…")
        message = ""
        // The user pressed Install next to the licence: that is their yes
        // to the app's licence. Source terms are never accepted here.
        run("install", wg("install --id " + W.quote(picked.id) + " --exact --source winget --silent --accept-package-agreements"))
    }
    function update() {
        if (!picked)
            return
        phase = "installing"
        progress = qsTr("Starting…")
        message = ""
        run("update", wg("upgrade --id " + W.quote(picked.id) + " --exact --source winget --silent --accept-package-agreements"))
    }
    // Starts an installed app by its name in the Start menu's list (winget
    // does not say which program it installed).
    function openApp() {
        if (!picked)
            return
        const have = installedOf(picked)
        const name = (have || picked).name
        message = ""
        // The Start menu's own entry when it is known: started by its id.
        if (have && have.appId) {
            run("open", "Start-Process ('shell:AppsFolder\\' + " + W.quote(have.appId) + ")")
            return
        }
        run("open", "$a = Get-StartApps | Where-Object { $_.Name -like ('*' + [WildcardPattern]::Escape(" + W.quote(name) + ") + '*') } | Select-Object -First 1; "
                    + "if ($a) { Start-Process ('shell:AppsFolder\\' + $a.AppID) } else { exit 3 }")
    }
    // The button next to the licence: Update, Open or Install.
    function act() {
        if (pickedMark === "update")
            update()
        else if (pickedMark === "installed" || phase === "installed")
            openApp()
        else
            install()
    }

    Component.onDestruction: {
        // Closed: nothing of ours keeps running.
        if (runId > 0)
            cmd.stop(runId)
        if (listRunId > 0)
            listCmd.stop(listRunId)
    }

    Command {
        id: listCmd
        onOutput: (id, line) => {
            if (id === root.listRunId)
                root.listOut.push(line)
        }
        onFinished: (id, exitCode) => {
            if (id !== root.listRunId)
                return
            root.listRunId = 0
            const text = root.listOut.join("\n")
            root.listOut = []
            if (exitCode !== 0 && !W.table(text).length) {
                root.installedState = "failed"
                return
            }
            root.installedMap = W.installed(text)
            root.installedState = "read"
        }
    }

    Command {
        id: cmd
        onOutput: (id, line) => {
            if (id !== root.runId)
                return
            root.out.push(line)
            if (root.runKind === "install" || root.runKind === "update") {
                const shown = W.lines(line).filter(l => l.trim()).pop()
                if (shown)
                    root.progress = shown.trim()
            }
        }
        onFinished: (id, exitCode) => {
            if (id !== root.runId)
                return
            root.runId = 0
            const text = root.out.join("\n")
            if (root.runKind !== "open" && W.asksForTerms(text)) {
                root.phase = "terms"
                root.message = qsTr("winget asks you to accept a source's terms first. Only you can do that: open a terminal, run winget there and answer it, then search again.")
                return
            }
            if (root.runKind === "search") {
                root.results = W.searchResults(text)
                root.phase = "idle"
                root.message = root.results.length ? "" : (exitCode === 0 ? qsTr("Nothing found.") : W.lines(text).filter(l => l.trim()).pop() || qsTr("Search failed"))
            } else if (root.runKind === "show") {
                const d = W.details(text)
                root.info = d
                const key = String(root.picked ? root.picked.id : d.id).toLowerCase()
                if (d.tags.length) {
                    const tags = Object.assign({}, root.knownTags)
                    tags[key] = d.tags
                    root.knownTags = tags
                }
                root.phase = exitCode === 0 ? "idle" : "failed"
                if (exitCode !== 0)
                    root.message = W.lines(text).filter(l => l.trim()).pop() || qsTr("Could not read the app")
            } else if (root.runKind === "install" || root.runKind === "update") {
                const updating = root.runKind === "update"
                root.phase = exitCode === 0 ? "installed" : "failed"
                root.message = exitCode === 0 ? (updating ? qsTr("%1 is up to date.") : qsTr("%1 is installed.")).arg(root.picked.name)
                                              : (updating ? qsTr("The update failed (%1): %2") : qsTr("The installation failed (%1): %2"))
                                                .arg(exitCode).arg(W.lines(text).filter(l => l.trim()).pop() || "")
                if (exitCode === 0)
                    root.loadInstalled(true)
            } else if (root.runKind === "open") {
                if (exitCode !== 0)
                    root.message = qsTr("%1 is not in the Start menu's list; start it from where it was installed.").arg(root.picked ? root.picked.name : "")
            }
        }
    }

    // An app's picture: its own icon, else its first letter on a tile in
    // the theme's accent.
    component AppIcon: Item {
        id: appIcon
        property var app: null
        property var host: null
        property int size: 32
        readonly property string source: host ? host.iconFor(app) : ""
        implicitWidth: size
        implicitHeight: size
        Image {
            id: themed
            objectName: "appIcon"
            anchors.fill: parent
            source: appIcon.source
            sourceSize: Qt.size(appIcon.size, appIcon.size)
            visible: appIcon.source !== "" && status !== Image.Error
            fillMode: Image.PreserveAspectFit
        }
        Rectangle {
            objectName: "letterTile"
            anchors.fill: parent
            visible: !themed.visible
            radius: Theme.metrics.radiusSmall
            color: Theme.colors.accent
            Label {
                anchors.centerIn: parent
                text: appIcon.host ? appIcon.host.letterOf(appIcon.app) : ""
                color: Theme.colors.onAccent
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(appIcon.size * 0.5)
                font.weight: Font.DemiBold
            }
        }
    }

    // "Installed" / "Update available" next to an app.
    component Mark: Label {
        property var app: null
        property var host: null
        readonly property string mark: host ? host.markOf(app) : ""
        readonly property var have: host ? host.installedOf(app) : null
        visible: mark !== ""
        text: mark === "update" ? qsTr("Update: %1").arg(have ? have.available : "")
                                : qsTr("Installed")
        // Not by colour alone: the words say it, and Narrator reads them.
        Accessible.role: Accessible.StaticText
        Accessible.name: host ? host.markText(app) : ""
        color: mark === "update" ? Theme.colors.accent : Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(11 * Theme.textScale)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        Label {
            text: qsTr("Get apps")
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(20 * Theme.textScale)
            font.weight: Font.DemiBold
            color: Theme.colors.text
        }
        Label {
            visible: !root.onWindows
            text: qsTr("Getting apps uses winget, which is a Windows tool. Use your distribution's software centre here.")
            color: Theme.colors.textSecondary
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        RowLayout {
            enabled: root.onWindows
            TextField {
                id: field
                objectName: "searchField"
                Layout.fillWidth: true
                placeholderText: qsTr("Search apps (for example: firefox, 7-zip, vlc)")
                Accessible.name: placeholderText
                onAccepted: root.search()
            }
            Button {
                text: qsTr("Search")
                highlighted: true
                enabled: field.text.trim().length > 0 && root.phase !== "installing"
                onClicked: root.search()
            }
        }
        // Categories: the start page's, or a filter on the results.
        Flow {
            objectName: "categories"
            visible: root.onWindows
            Layout.fillWidth: true
            spacing: 6
            Button {
                objectName: "category:"
                visible: root.searched
                text: qsTr("All")
                checkable: true
                autoExclusive: true // a click on the chosen one leaves it chosen
                checked: root.category === ""
                flat: !checked
                Accessible.name: qsTr("All categories")
                Accessible.description: qsTr("Show every result")
                onClicked: root.category = ""
            }
            Repeater {
                model: root.categories
                Button {
                    required property string modelData
                    objectName: "category:" + modelData
                    text: root.categoryLabel(modelData)
                    checkable: true
                    autoExclusive: true
                    checked: root.searched ? root.category === modelData : root.startCategory === modelData
                    flat: !checked
                    Accessible.name: text
                    Accessible.description: root.searched ? qsTr("Show only the results in this category")
                                                          : qsTr("Show well-known apps in this category")
                    onClicked: {
                        if (root.searched)
                            root.category = modelData
                        else
                            root.startCategory = modelData
                    }
                }
            }
        }
        Label {
            visible: root.message.length > 0
            objectName: "message"
            Layout.fillWidth: true
            text: root.message
            wrapMode: Text.Wrap
            color: root.phase === "failed" || root.phase === "terms" ? Theme.colors.error : Theme.colors.textSecondary
        }
        RowLayout {
            visible: root.phase === "terms"
            Button {
                text: qsTr("Open a terminal")
                // The search text quoted for the new PowerShell, then that
                // whole command quoted for this one: typed ; or $ stay text.
                // A " would be torn apart by the command line, so it goes.
                onClicked: cmd.runScript("Start-Process powershell.exe -ArgumentList '-NoExit', '-Command', "
                                         + W.quote("winget search " + W.quote(field.text.trim().replace(/"/g, "")) + " --source winget"))
            }
        }
        BusyIndicator {
            visible: root.phase === "searching" || root.phase === "reading"
            running: visible
            Layout.alignment: Qt.AlignHCenter
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            // Results, or before a search the start page's well-known apps.
            ListView {
                id: list
                objectName: "results"
                Layout.preferredWidth: 300
                Layout.fillHeight: true
                clip: true
                visible: root.onWindows
                model: root.searched ? root.shownResults : root.popularIn(root.startCategory)
                delegate: ItemDelegate {
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    highlighted: root.picked && root.picked.id === modelData.id
                    // One line for Narrator: the name, then the mark.
                    Accessible.role: Accessible.ListItem
                    Accessible.name: modelData.name + (root.markText(modelData) ? ", " + root.markText(modelData) : "")
                    Accessible.onPressAction: root.pick(modelData)
                    Keys.onReturnPressed: root.pick(modelData)
                    Keys.onEnterPressed: root.pick(modelData)
                    contentItem: RowLayout {
                        spacing: 8
                        AppIcon {
                            app: modelData
                            host: root
                            size: 28
                        }
                        Column {
                            Layout.fillWidth: true
                            Label { text: modelData.name; color: Theme.colors.text; font.family: Theme.fonts.ui; font.pixelSize: Math.round(13 * Theme.textScale); elide: Text.ElideRight; width: parent.width }
                            Label { text: modelData.id + (modelData.version ? " · " + modelData.version : ""); color: Theme.colors.textSecondary; font.family: Theme.fonts.ui; font.pixelSize: Math.round(11 * Theme.textScale); elide: Text.ElideRight; width: parent.width }
                        }
                        Mark {
                            objectName: "mark"
                            app: modelData
                            host: root
                        }
                    }
                    onClicked: root.pick(modelData)
                }
                ScrollBar.vertical: ScrollBar {}
                Label {
                    anchors.centerIn: parent
                    visible: root.searched && root.results.length > 0 && root.shownResults.length === 0
                    text: qsTr("None of the results is in this category.")
                    color: Theme.colors.textSecondary
                }
            }

            // The picked app: it scrolls when it is taller than the room (a
            // small screen, a large text size), the keyboard's item kept in
            // view (FocusInView beside it: a ScrollView sizes itself by its
            // one child), PageUp/PageDown paging.
            FocusInView { id: detailInView; flickable: detailScroll.contentItem }
            ScrollView {
                id: detailScroll
                objectName: "detailScroll"
                visible: root.picked !== null
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                Keys.onPressed: (event) => detailInView.pageKey(event)

                ColumnLayout {
                    width: detailScroll.availableWidth
                    spacing: 6
                    RowLayout {
                        spacing: 10
                        AppIcon {
                            app: root.picked
                            host: root
                            size: 48
                        }
                        Label {
                            objectName: "appName"
                            text: root.info && root.info.name ? root.info.name : (root.picked ? root.picked.name : "")
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(18 * Theme.textScale)
                            font.weight: Font.DemiBold
                            color: Theme.colors.text
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                        }
                    }
                    Label {
                        text: root.info && root.info.publisher ? root.info.publisher : ""
                        visible: text.length > 0
                        color: Theme.colors.textSecondary
                    }
                    Label {
                        objectName: "appCategory"
                        readonly property string key: root.categoryOf(root.picked)
                        visible: key !== ""
                        text: root.categoryLabel(key)
                        color: Theme.colors.textSecondary
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    Label {
                        objectName: "appDescription"
                        text: root.info ? root.info.description : ""
                        visible: text.length > 0
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                        color: Theme.colors.text
                    }
                    Label {
                        text: root.picked ? root.picked.id + (root.info && root.info.version ? " · " + root.info.version : "") : ""
                        color: Theme.colors.textSecondary
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    Mark {
                        objectName: "pickedMark"
                        app: root.picked
                        host: root
                        text: mark === "update" ? qsTr("Installed: %1, update available: %2").arg(have ? have.version : "").arg(have ? have.available : "")
                                                : have && have.version ? qsTr("Installed: %1").arg(have.version)
                                                : qsTr("Installed")
                        Accessible.name: text
                    }
                    Label {
                        visible: text !== ""
                        text: root.info ? root.webLink(root.info.homepage) : ""
                        textFormat: Text.StyledText
                        linkColor: Theme.colors.accent
                        onLinkActivated: link => root.openWebLink(link)
                    }
                    Item { Layout.preferredHeight: 6 }
                    // The licence the user accepts by installing.
                    Label {
                        objectName: "licence"
                        visible: root.info !== null && root.pickedMark !== "installed"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        textFormat: Text.StyledText
                        linkColor: Theme.colors.accent
                        color: Theme.colors.textSecondary
                        font.pixelSize: Math.round(11 * Theme.textScale)
                        text: root.info ? qsTr("Installing means you accept the app's licence: %1. The app comes from its publisher; winget and µShellNT do not check it.")
                                              .arg(root.webLink(root.info.licenseUrl, root.info.license)
                                                   || String(root.info.license || qsTr("see the publisher")).replace(/&/g, "&amp;").replace(/</g, "&lt;")) : ""
                        onLinkActivated: link => root.openWebLink(link)
                    }
                    RowLayout {
                        Button {
                            objectName: "installButton"
                            text: root.phase === "installing" ? (root.runKind === "update" ? qsTr("Updating…") : qsTr("Installing…"))
                                : root.pickedMark === "update" ? qsTr("Update to %1").arg(root.installedOf(root.picked).available)
                                : (root.pickedMark === "installed" || root.phase === "installed") ? qsTr("Open")
                                : qsTr("Install")
                            highlighted: true
                            // Installing needs the licence read first; Open and
                            // Update need only the list.
                            enabled: root.picked !== null && root.phase !== "installing" && root.phase !== "reading"
                                     && (root.info !== null || root.pickedMark !== "")
                            onClicked: root.act()
                        }
                        BusyIndicator {
                            visible: root.phase === "installing"
                            running: visible
                            implicitWidth: 28
                            implicitHeight: 28
                        }
                        Label {
                            visible: root.phase === "installing"
                            text: root.progress
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            color: Theme.colors.textSecondary
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                    }
                }
            }
        }
    }
}
