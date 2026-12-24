// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The plugin index: every installed plugin with what it is, whether it runs
// here (or why not) and what it may do, said as plainly as a phone says it:
// "Connects to api.example.com", "Reads files in your Documents folder".
// One that asks for nothing says so. Filtered as you type (name, id, kind,
// a permission); "Not running" shows only those that did not load. A switch
// turns a plugin off or on (the layout's "disabledPlugins", one undo step);
// it counts at once, without a restart: a widget leaves every bar or comes
// back to its places, a panel closes, the palette drops or adds a command's
// entries, and a service (a provider, a program of its own) stops once no
// plugin that is on needs it and starts again when one does. The bars the
// layout shows, the theme in use, this list and what the administrator
// turned off have no switch that turns them off.
//
// "Add a plugin" takes a folder or an archive (.zip, .tar.gz ...) that is on
// this computer - nothing is downloaded, there is no online catalogue - and
// says what it is and what it asks to do before anything is copied. Plugins
// the user added can be removed again; a removed one is kept aside and "Put
// back" brings it back. The shell's own plugins are turned off, not removed.
Rectangle {
    id: root
    // The two add buttons with room for their note, and the filter beside
    // its check box: Panels::fit makes the panel that wide (up to what its
    // monitor leaves free) when a large text size asks for more.
    implicitWidth: Math.max(addFolderButton.implicitWidth + addArchiveButton.implicitWidth + 160,
                            problemsOnlyBox.implicitWidth + 240) + 32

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

    property var all: PluginIndex.plugins()
    property bool problemsOnly: false
    property string message: ""
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: if (message !== "") Accessible.announce(message)
    property var offer: null        // what PluginIndex.inspectLater() read, until added or cancelled
    property real unpackDone: 0     // while an archive unpacks on the shell's install thread
    property real unpackTotal: 0
    property string lastRemoved: "" // for "Put back"
    readonly property var shown: {
        const f = filter.text.trim().toLowerCase()
        return all.filter(p => (!problemsOnly || !p.loaded)
                          && (!f || [p.name, p.id, p.kind, p.description].concat(p.permissions.map(x => root.permissionText(x)))
                                        .some(s => String(s).toLowerCase().indexOf(f) >= 0)))
    }
    readonly property int notLoaded: all.filter(p => !p.loaded).length

    color: Theme.colors.background

    function kindText(kind) {
        switch (kind) {
        case "provider": return qsTr("Service")
        case "widget": return qsTr("Widget")
        case "surface": return qsTr("Bar")
        case "panel": return qsTr("Panel")
        case "theme": return qsTr("Theme")
        case "command": return qsTr("Command")
        case "language": return qsTr("Language")
        default: return kind
        }
    }
    function folderText(folder) {
        switch (folder) {
        case "home": return qsTr("your home folder")
        case "documents": return qsTr("your Documents folder")
        case "downloads": return qsTr("your Downloads folder")
        case "pictures": return qsTr("your Pictures folder")
        case "music": return qsTr("your Music folder")
        case "videos": return qsTr("your Videos folder")
        case "config": return qsTr("your apps' settings")
        default: return folder
        }
    }
    // Something it tried without asking for it, and how often (this session).
    function refusedText(r) {
        switch (r.kind) {
        case "launch": return qsTr("Tried to open apps, files or links without asking - refused %n time(s)", "", r.count)
        case "processes": return qsTr("Tried to start programs without asking - refused %n time(s)", "", r.count)
        case "windows": return qsTr("Tried to close, move or hide other apps' windows without asking - refused %n time(s)", "", r.count)
        case "secrets": return qsTr("Tried to touch secrets that are not its own - refused %n time(s)", "", r.count)
        case "internal": return qsTr("Tried to use what the shell keeps for its own bars and panels - refused %n time(s)", "", r.count)
        case "shell": return qsTr("Tried to run the shell's own commands - refused %n time(s)", "", r.count)
        default: return qsTr("Tried to %1 without asking - refused %n time(s)", "", r.count).arg(r.kind)
        }
    }
    // One permission in plain words.
    function permissionText(p) {
        switch (p.kind) {
        case "network": return p.detail.startsWith("*.") ? qsTr("Connects to %1 and its subdomains").arg(p.detail.slice(2))
                                                         : qsTr("Connects to %1").arg(p.detail)
        case "secrets": return qsTr("Keeps and uses its own keys and passwords")
        case "launch": return qsTr("Opens apps, files and web pages")
        case "processes": return qsTr("Runs programs on this computer and reads what they print")
        case "windows": return qsTr("Closes, moves, hides and minimises other apps' windows")
        case "files": return qsTr("Reads files in %1").arg(folderText(p.detail))
        case "system": return p.detail === "location" ? qsTr("Needs your location turned on in Windows' privacy settings")
                            : p.detail === "microphone" ? qsTr("Needs the microphone turned on in Windows' privacy settings")
                            : p.detail === "camera" ? qsTr("Needs the camera turned on in Windows' privacy settings")
                            : p.detail === "notifications" ? qsTr("Reads Windows' notifications, once you allow it")
                            : qsTr("Needs %1 turned on in Windows' privacy settings").arg(p.detail)
        default: return p.kind + (p.detail ? ": " + p.detail : "")
        }
    }
    // Why a switch did not move, in words.
    function refusalText(why) {
        switch (why) {
        case "locked": return qsTr("The layout is locked: unlock it to turn plugins off or on.")
        case "readonly": return qsTr("Plugins cannot be turned off or on now (safe mode?).")
        case "policy": return qsTr("Your administrator decides about this plugin.")
        case "surface": return qsTr("Your layout shows this bar: take it out of the layout first.")
        case "theme": return qsTr("This is the theme in use: pick another theme first.")
        case "self": return qsTr("This list cannot turn itself off.")
        default: return qsTr("This plugin is not installed any more.")
        }
    }
    function fixedText(fixed) {
        switch (fixed) {
        case "policy": return qsTr("Your administrator keeps this plugin off.")
        case "surface": return qsTr("Cannot be turned off: your layout shows this bar.")
        case "theme": return qsTr("Cannot be turned off: it is the theme in use.")
        case "self": return qsTr("Cannot be turned off: it is this list.")
        default: return ""
        }
    }
    function turn(id, off) {
        const why = PluginIndex.setTurnedOff(id, off)
        message = why !== "" ? refusalText(why)
                : off ? qsTr("Turned off.") : qsTr("Turned on.")
        lastRemoved = ""
        all = PluginIndex.plugins()
    }
    function sourceText(source) {
        switch (source) {
        case "official": return qsTr("comes with the shell")
        case "user": return qsTr("added by you")
        default: return qsTr("from a development folder")
        }
    }
    // A folder or an archive picked: what it is and what it asks, before anything is copied.
    // Read on the shell's install thread (an archive may take a while to
    // unpack): the panel and the bars stay usable, the offer comes with
    // PluginIndex.inspected().
    function offerFrom(url) {
        lastRemoved = ""
        message = ""
        offer = null
        unpackDone = 0
        unpackTotal = 0
        const why = PluginIndex.inspectLater(String(url))
        if (why === "busy")
            message = qsTr("Something else is being installed: try again when it is done.")
        else if (why === "locked")
            message = qsTr("The layout is locked: unlock it to add plugins.")
        else if (why !== "")
            message = qsTr("Plugins cannot be added now (safe mode?).")
    }
    function confirmInstall() {
        if (!offer || !offer.ok)
            return
        const name = offer.name
        const live = offer.live
        const why = PluginIndex.install()
        message = why === "" ? (live ? qsTr("%1 is added.").arg(name)
                                     : qsTr("%1 is added; it starts when the shell starts again.").arg(name))
                             : qsTr("%1 was not added: %2").arg(name).arg(why)
        offer = null
    }
    function cancelInstall() {
        PluginIndex.dismiss()
        offer = null
    }
    function removePlugin(id) {
        const p = all.find(x => x.id === id)
        const why = PluginIndex.remove(id)
        if (why === "") {
            lastRemoved = id
            message = qsTr("%1 is removed.").arg(p ? p.name : id)
        } else {
            lastRemoved = ""
            message = why === "official" ? qsTr("It comes with the shell: turn it off instead.")
                    : why === "other" ? qsTr("It is in a development folder: remove it there.")
                    : why === "surface" || why === "theme" || why === "locked" || why === "readonly" ? refusalText(why)
                    : qsTr("Not removed: %1").arg(why)
        }
    }
    function putBack() {
        const id = lastRemoved
        const why = PluginIndex.putBack(id)
        message = why === "" ? qsTr("%1 is back.").arg(id) : qsTr("Not put back: %1").arg(why)
        lastRemoved = ""
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Add a plugin from a folder")
        onAccepted: root.offerFrom(selectedFolder)
    }
    FileDialog {
        id: archiveDialog
        title: qsTr("Add a plugin from an archive")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Archives (*.zip *.tar *.tar.gz *.tgz *.tar.xz *.txz *.tar.bz2 *.tar.zst)")]
        onAccepted: root.offerFrom(selectedFile)
    }

    Connections {
        target: PluginIndex
        function onChanged() { root.all = PluginIndex.plugins() } // also an undo in edit mode
        function onInspected(map) {
            if (map.cancelled) {
                root.message = qsTr("Not added: you stopped it.")
                return
            }
            root.offer = map
        }
        function onInspectProgress(done, total) {
            root.unpackDone = done
            root.unpackTotal = total
        }
    }

    function reasonText(reason) {
        if (reason === "turned off by you")
            return qsTr("Turned off by you")
        if (reason.startsWith("turned off by the administrator"))
            return qsTr("Turned off by your administrator")
        if (reason.startsWith("not for "))
            return qsTr("Not made for this system (%1)").arg(reason.slice(8))
        if (reason.startsWith("safe mode"))
            return qsTr("Off in safe mode: only the shell's own plugins run")
        if (reason.startsWith("same id as "))
            return qsTr("Another plugin with the same name came first")
        if (reason.startsWith("ushellnt.* ids"))
            return qsTr("Its name is kept for the shell's own plugins: it may not stand in for one")
        return reason
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        // The top - title, adding, an offer (its permissions can run long) -
        // scrolls when it is taller than its share of the room (a small
        // screen, a large text size); the keyboard's item kept in view
        // (FocusInView beside it: a ScrollView sizes itself by its one
        // child), PageUp/PageDown paging. The filter and the list stay below.
        FocusInView { id: topInView; flickable: topScroll.contentItem }
        ScrollView {
            id: topScroll
            objectName: "topScroll"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(topColumn.implicitHeight, Math.max(96, (root.height - 32) * 0.6))
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => topInView.pageKey(event)

            ColumnLayout {
                id: topColumn
                width: topScroll.availableWidth
                spacing: 10
                Label {
                    text: qsTr("Plugins")
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(20 * Theme.textScale)
                    font.weight: Font.DemiBold
                    color: Theme.colors.text
                }
                Label {
                    objectName: "summary"
                    text: qsTr("%n installed", "", root.all.length)
                          + (root.notLoaded > 0 ? " · " + qsTr("%n not running", "", root.notLoaded) : "")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                }
                // The administrator's policy turned adding plugins off.
                Label {
                    objectName: "installFixed"
                    Layout.fillWidth: true
                    visible: Shell.policy.pluginInstallOff === true
                    text: qsTr("Adding plugins: set by your organisation")
                    Accessible.name: text
                    wrapMode: Text.Wrap
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: PluginIndex.canInstall && Shell.policy.pluginInstallOff !== true
                    Button {
                        id: addFolderButton
                        objectName: "addFolder"
                        text: qsTr("Add from a folder…")
                        enabled: !PluginIndex.inspecting
                        onClicked: folderDialog.open()
                    }
                    Button {
                        id: addArchiveButton
                        objectName: "addArchive"
                        text: qsTr("Add from an archive…")
                        enabled: !PluginIndex.inspecting
                        onClicked: archiveDialog.open()
                    }
                    Label {
                        text: qsTr("Only files on this computer: nothing is downloaded.")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                    }
                }

                // An archive being unpacked to see what is in it: how far, and a way out.
                RowLayout {
                    objectName: "unpacking"
                    visible: PluginIndex.inspecting
                    Layout.fillWidth: true
                    spacing: 8
                    ProgressBar {
                        objectName: "unpackProgress"
                        Accessible.name: qsTr("Adding a plugin")
                        Accessible.description: unpackTextLabel.text
                        from: 0
                        to: Math.max(1, root.unpackTotal)
                        value: root.unpackDone
                        indeterminate: root.unpackTotal <= 0
                        Layout.preferredWidth: 140
                    }
                    Label {
                        id: unpackTextLabel
                        objectName: "unpackText"
                        text: root.unpackTotal > 0 ? qsTr("Unpacking: %1 of %2 files").arg(root.unpackDone).arg(root.unpackTotal)
                                                   : qsTr("Looking into the archive…")
                        textFormat: Text.PlainText
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Button {
                        objectName: "unpackCancel"
                        text: qsTr("Stop")
                        onClicked: PluginIndex.cancelInspect()
                    }
                }

                // What a picked plugin is and asks to do, before it is copied.
                Rectangle {
                    objectName: "offer"
                    visible: root.offer !== null
                    Layout.fillWidth: true
                    implicitHeight: offerBody.implicitHeight + 20
                    radius: 8
                    color: Qt.alpha(Theme.colors.accent, 0.08)
                    border.color: Qt.alpha(Theme.colors.accent, 0.5)

                    ColumnLayout {
                        id: offerBody
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 4
                        Label {
                            objectName: "offerTitle"
                            text: root.offer && root.offer.id
                                  ? qsTr("Add %1?").arg(root.offer.name) + "  " + [root.kindText(root.offer.kind),
                                        qsTr("version %1").arg(root.offer.version), root.offer.id].join(" · ")
                                  : qsTr("This cannot be added")
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(14 * Theme.textScale)
                            font.weight: Font.DemiBold
                            color: Theme.colors.text
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        Label {
                            visible: text !== ""
                            text: root.offer ? root.offer.description || "" : ""
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        Label {
                            visible: root.offer !== null && root.offer.ok
                            text: root.offer && root.offer.permissions.length > 0 ? qsTr("It will be able to:")
                                                                                 : qsTr("It asks for nothing beyond showing itself.")
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Repeater {
                            model: root.offer && root.offer.ok ? root.offer.permissions : []
                            delegate: Label {
                                required property var modelData
                                objectName: "offerPerm:" + modelData.kind + (modelData.detail ? ":" + modelData.detail : "")
                                text: "•  " + root.permissionText(modelData)
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                        Repeater {
                            model: root.offer ? root.offer.warnings : []
                            delegate: Label {
                                required property var modelData
                                text: "•  " + modelData
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                        Label {
                            objectName: "offerProblems"
                            visible: root.offer !== null && !root.offer.ok
                            text: root.offer ? root.offer.problems.join("\n") : ""
                            color: Theme.colors.warning
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        Label {
                            visible: root.offer !== null && root.offer.ok && !root.offer.live
                            text: qsTr("A service: it starts when the shell starts again.")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                        RowLayout {
                            Button {
                                objectName: "offerAdd"
                                visible: root.offer !== null && root.offer.ok
                                text: root.offer && root.offer.replaces ? qsTr("Replace") : qsTr("Add")
                                highlighted: true
                                onClicked: root.confirmInstall()
                            }
                            Button {
                                objectName: "offerCancel"
                                text: root.offer !== null && root.offer.ok ? qsTr("Cancel") : qsTr("Close")
                                onClicked: root.cancelInstall()
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            TextField {
                id: filter
                objectName: "filter"
                placeholderText: qsTr("Find a plugin or a permission")
                Accessible.name: placeholderText
                Layout.fillWidth: true
            }
            CheckBox {
                id: problemsOnlyBox
                objectName: "problemsOnly"
                text: qsTr("Not running")
                checked: root.problemsOnly
                onToggled: root.problemsOnly = checked
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.message !== ""
            Label {
                objectName: "message"
                text: root.message
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Button {
                objectName: "putBack"
                visible: root.lastRemoved !== ""
                text: qsTr("Put back")
                onClicked: root.putBack()
            }
        }
        ListView {
            id: list
            objectName: "pluginList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: root.shown.length
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: card
                required property int index
                readonly property var p: root.shown[index] || ({ permissions: [], platforms: [], provides: [] })
                objectName: "plugin:" + (p.id || "")
                width: ListView.view.width - 12
                implicitHeight: body.implicitHeight + 20
                radius: 8
                // The theme's card, as the other panels' cards (a tint of the
                // text over the background made a grey the theme does not
                // have - tst_windowlook, VM run 23).
                color: Theme.colors.card
                border.color: card.p.loaded ? Theme.colors.surfaceBorder : Qt.alpha(Theme.colors.warning, 0.6)

                ColumnLayout {
                    id: body
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: card.p.name || ""
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(14 * Theme.textScale)
                            font.weight: Font.DemiBold
                            color: Theme.colors.text
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }
                        Button {
                            objectName: "remove"
                            visible: card.p.removable === true
                            text: qsTr("Remove")
                            flat: true
                            onClicked: root.removePlugin(card.p.id)
                        }
                        Label {
                            objectName: "status"
                            text: card.p.loaded ? qsTr("Running") : qsTr("Not running")
                            color: card.p.loaded ? Theme.colors.success : Theme.colors.warning
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        // On: the plugin may run. Counts at once, a service's too.
                        Switch {
                            objectName: "switch"
                            Accessible.name: qsTr("%1 may run").arg(card.p.name || card.p.id)
                            checked: !card.p.off
                            enabled: card.p.canSwitch === true
                            onToggled: root.turn(card.p.id, !checked)
                            ToolTip.visible: hovered && !enabled
                            ToolTip.text: root.fixedText(card.p.fixed) || qsTr("Cannot be changed now")
                        }
                    }
                    Label {
                        objectName: "fixed"
                        visible: text !== "" && card.p.fixed !== "policy"
                        text: root.fixedText(card.p.fixed)
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    // A service turned on that was off since the start: what
                    // asked for it meanwhile (nobody answered) gets it at the
                    // next start; everything else has it now.
                    Label {
                        objectName: "restart"
                        visible: card.p.restart === true
                        text: qsTr("Widgets that asked for it while it was off get it when the shell starts again")
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                        color: Theme.colors.accent
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    Label {
                        objectName: "facts"
                        text: [root.kindText(card.p.kind), card.p.version ? qsTr("version %1").arg(card.p.version) : "",
                               root.sourceText(card.p.source),
                               card.p.platforms.length ? card.p.platforms.join(", ") : qsTr("every system")]
                              .filter(s => s).join(" · ")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    Label {
                        visible: text !== ""
                        text: card.p.description || ""
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Label {
                        objectName: "reason"
                        visible: !card.p.loaded
                        text: root.reasonText(card.p.reason || "")
                        color: Theme.colors.warning
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                    Label {
                        text: qsTr("It can:")
                        visible: card.p.permissions.length > 0
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        Layout.topMargin: 2
                    }
                    Repeater {
                        model: card.p.permissions
                        delegate: Label {
                            required property var modelData
                            objectName: "perm:" + modelData.kind + (modelData.detail ? ":" + modelData.detail : "")
                            text: "•  " + root.permissionText(modelData)
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                    Repeater {
                        model: card.p.refused || []
                        delegate: Label {
                            required property var modelData
                            objectName: "refused:" + modelData.kind
                            text: "•  " + root.refusedText(modelData)
                            color: Theme.colors.error
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                    Label {
                        objectName: "noPermissions"
                        visible: card.p.permissions.length === 0
                        text: qsTr("Asks for nothing beyond showing itself")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                }
            }
        }
        Label {
            objectName: "empty"
            visible: root.shown.length === 0
            text: qsTr("No plugin matches.")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
        }
    }
}
