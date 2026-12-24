// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// First start (ROADMAP 0.8), opened once for a user with no layout of their
// own, and again from the bars' menu, `ushellnt msg welcome [page]` and
// Ctrl+Alt+Shift+H (the keys):
//   Look     the presets as pictures - one click tries it (on trial: the
//            bar at the top keeps it or goes back)
//   Start    "Start µShellNT when you sign in": off until the user says so
//            (Shell.autostart - the Store package's startup task, or the
//            Run key of a build of one's own), and the shell's language
//            (Language: as Windows, or one picked)
//   Missing  what plugins asked for that only the user can give (Windows'
//            privacy switches, each with its Settings page - the shell
//            never turns them on itself; a key a plugin cannot work
//            without, with a field for it; an address only a turned-off
//            plugin connects to, with the plugin index; plugins the
//            administrator turned off), what does not work now
//            (`ushellnt msg missing`), and a problem report
//   Keys     every shortcut the shell knows of (`ushellnt msg keys`)
//   About    the version, the way back to Windows' taskbar and where to
//            report a problem (two lines), the Qt it runs on under the
//            LGPL-3.0 with a link
//            to that Qt's source, and the licence texts that ship with it
//            and where it came from (the Microsoft Store, its licence -
//            which limits nothing - with Rate and, in a trial, Buy; the
//            GitHub edition says it is that, with no Store lines)
// It is an ordinary window, never over the whole screen: the bars work
// whether it is open or not. Esc or Close closes it; Ctrl+Tab and
// Ctrl+PageDown (with Shift / PageUp: back) go from page to page; the
// keyboard starts on the page's tab.
Rectangle {
    id: root

    focus: true
    Keys.onEscapePressed: Shell.closePanel(root.pluginId)
    Keys.onPressed: (event) => {
        const back = (event.key === Qt.Key_Backtab) || (event.key === Qt.Key_Tab && (event.modifiers & Qt.ShiftModifier))
                     || event.key === Qt.Key_PageUp
        const next = event.key === Qt.Key_Tab || event.key === Qt.Key_PageDown
        if (!(event.modifiers & Qt.ControlModifier) || !(back || next))
            return
        root.turnPage(back ? -1 : 1)
        event.accepted = true
    }

    property string pluginId
    // What the administrator's policy sets (Shell.policy): those choices
    // are shown as "Set by your organisation", not offered.
    readonly property var fixed: Shell.policy.fixed || []
    function isFixed(key) { return root.fixed.indexOf(key) >= 0 }
    property var settings: ({})

    readonly property var pages: ["look", "start", "missing", "keys", "about"]
    readonly property var licences: Shell.licences()
    property string licencePath: licences.length > 0 ? licences[0].path : ""
    readonly property string licenceText: licencePath ? Shell.licenceText(licencePath) : ""
    property int presetsRevision: 0
    readonly property var presets: presetsRevision >= 0 && Shell.languageRevision >= 0 ? Shell.presets() : []
    property string missingText: ""
    // Shell.permissionNeeds() that are not given: { kind, detail, plugins,
    // names, title, state, settings, open, ok }.
    property var needs: []
    readonly property QtObject autostart: Shell.autostart
    ListModel { id: keysModel } // { group, keys, what }
    readonly property int keyCount: keysModel.count
    property string message: ""
    // Set when `message` is an "On trial" line: it goes once the trial is
    // kept or reverted, so the page never says a finished trial still runs.
    property bool trialNote: false
    function noteTrial(text) {
        message = text // clears trialNote first
        trialNote = true
    }
    Connections {
        target: Shell
        function onTrialChanged() {
            if (!Shell.trialActive && root.trialNote)
                root.message = ""
        }
        // Chosen on the Start page, or by `msg language`: the keys and what
        // is missing are the core's words.
        function onLanguageChanged() { root.refresh() }
    }
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: {
        trialNote = false
        if (message !== "")
            Accessible.announce(message)
    }

    color: Theme.colors.background

    function refresh() {
        refreshMissing()
        if (autostart)
            autostart.refresh()
        keysModel.clear()
        for (const line of String(Shell.command(["keys", "tsv"]).output || "").split("\n")) {
            const [group, keys, what] = line.split("\t")
            if (keys)
                keysModel.append({ group, keys, what })
        }
    }
    // What is missing now. The rows are made anew only when they changed: a
    // key being typed into one stays.
    function refreshMissing() {
        const now = Shell.permissionNeeds().filter(n => !n.ok)
        if (JSON.stringify(now) !== JSON.stringify(needs))
            needs = now
        // The permissions have their own rows above: the rest as text.
        const lines = String(Shell.command(["missing"]).output || "").split("\n")
            .filter(l => !l.startsWith("permission: ") && !l.startsWith("network: ")
                         && !l.startsWith("secret: ") && !l.startsWith("policy: ")
                         && !l.startsWith("nothing - ")) // said below, in the user's language
        missingText = lines.join("\n")
                      || (needs.length > 0 ? "" : qsTr("nothing - everything asked for is there"))
    }
    // The page follows what changes while it is looked at: services still
    // starting on the first start, a switch turned in Windows' settings.
    Timer {
        interval: 2000
        repeat: true
        triggeredOnStart: true
        running: tabs.currentIndex === root.pages.indexOf("missing") && root.visible
        onTriggered: root.refreshMissing()
    }
    // One need in plain words.
    function needText(n) {
        const who = (n.names && n.names.length > 0 ? n.names : n.plugins).join(", ")
        if (n.kind === "network" && n.state === "plugin-off")
            return qsTr("%1 connects to %2, but it is turned off - it was not let through. The plugin list turns it on.").arg(who).arg(n.detail)
        if (n.kind === "network" && n.state === "off-policy")
            return qsTr("%1 connects to %2, but your organisation turned it off - it was not let through.").arg(who).arg(n.detail)
        if (n.kind === "network")
            return qsTr("Something asked for %1, which no plugin says it connects to - it was not let through.").arg(n.detail)
        if (n.kind === "secret")
            return qsTr("%1 needs %2 to work, and it is not set.").arg(who).arg(n.title)
        if (n.kind === "policy")
            return qsTr("%1 is turned off by your organisation - only they can turn it on.").arg(who)
        const what = n.kind === "location" ? qsTr("Your location")
                   : n.kind === "microphone" ? qsTr("The microphone")
                   : n.kind === "camera" ? qsTr("The camera")
                   : n.kind === "notifications" ? qsTr("Reading Windows' notifications")
                   : n.kind
        const why = n.state === "off-device" ? qsTr("is off for this whole computer")
                  : n.state === "off-user" ? qsTr("is off for you")
                  : n.state === "off-desktop-apps" ? qsTr("is off for desktop apps")
                  : n.state === "off-app" ? qsTr("is off for µShellNT")
                  : n.state === "not-asked" ? qsTr("is not allowed yet")
                  : n.state === "store-only" ? qsTr("works only in the Store version")
                  : n.state
        return qsTr("%1 %2 - %3 asked for it.").arg(what).arg(why).arg(who)
    }
    // A shortcut's keys now, by the names on the user's keyboard ("" when it
    // has none): `ushellnt msg shortcut <id>`.
    function keyOf(id) {
        const r = Shell.command(["shortcut", id])
        return r.ok ? Shell.keyNames(String(r.output || "").trim()) : ""
    }
    // To the next (+1) or previous (-1) page, round; the keyboard on its tab.
    function turnPage(step) {
        tabs.currentIndex = (tabs.currentIndex + step + pages.length) % pages.length
        if (tabs.currentItem)
            tabs.currentItem.forceActiveFocus(Qt.TabFocusReason)
    }
    // PageUp/PageDown in a page that scrolls, but not with Ctrl: that one
    // turns the page (root's Keys).
    function pageKeyIn(view, event) {
        if ((event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown))
            return
        view.pageKey(event)
    }
    // A language's name in its own words ("pl" -> "Polski").
    function languageName(code) {
        const l = Language.languages().find(x => x.code === code)
        return l ? l.name : code
    }
    function autostartText(state) {
        switch (state) {
        case "enabled": return qsTr("µShellNT starts when you sign in.")
        case "disabled": return qsTr("µShellNT does not start on its own - only when you start it.")
        case "disabled-by-user": return qsTr("You turned this off in Windows' settings. Only you can turn it on again, there.")
        case "disabled-by-policy": return qsTr("Your organisation turned this off.")
        case "enabled-by-policy": return qsTr("Your organisation has µShellNT start when you sign in.")
        case "unavailable": return qsTr("Your desktop session decides what starts when you sign in.")
        default: return qsTr("Looking…")
        }
    }

    // Windows' answer to "Allow…" comes later: the list again then.
    Timer {
        id: askedTimer
        interval: 1500
        onTriggered: root.refresh()
    }
    Connections {
        target: NotificationCenter
        function onChanged() {
            if (askedTimer.running)
                askedTimer.restart()
        }
    }

    Component.onCompleted: {
        const page = String(Shell.state("welcome", "page", "look"))
        tabs.currentIndex = Math.max(0, pages.indexOf(page))
        refresh()
        // The keyboard (and Narrator) start on the page's tab.
        if (tabs.currentItem)
            tabs.currentItem.forceActiveFocus(Qt.TabFocusReason)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 12

        Text {
            text: qsTr("Welcome to µShellNT")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(22 * Theme.textScale)
            font.weight: Font.DemiBold
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Bars made of widgets, on top of Windows. Choose a look to start from - everything can be changed later with a right click on a bar.")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.textScale)
        }

        TabBar {
            id: tabs
            objectName: "tabs"
            Layout.fillWidth: true
            TabButton { text: qsTr("Look") }
            TabButton { text: qsTr("Start") }
            TabButton { text: qsTr("What is missing") }
            TabButton { text: qsTr("Keys") }
            TabButton { text: qsTr("About") }
        }

        // The keyboard's item kept in view on the pages that scroll,
        // PageUp/PageDown paging (outside the pages: each would be a page).
        FocusInView { id: lookInView; flickable: lookScroll.contentItem }
        FocusInView { id: startInView; flickable: startScroll.contentItem }
        FocusInView { id: needsInView; flickable: needsScroll.contentItem }
        FocusInView { id: aboutInView; flickable: aboutTopScroll.contentItem }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: tabs.currentIndex

            // Look: the presets as pictures.
            ScrollView {
                id: lookScroll
                clip: true
                contentWidth: availableWidth
                Keys.onPressed: (event) => root.pageKeyIn(lookInView, event)
                ColumnLayout {
                    width: lookScroll.availableWidth
                    spacing: 8
                    Text {
                        objectName: "lookFixed"
                        Layout.fillWidth: true
                        visible: root.isFixed("theme") || root.isFixed("colors") || root.isFixed("accent")
                        wrapMode: Text.WordWrap
                        text: qsTr("The colours and the theme: set by your organisation. A look tried here keeps them.")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: Math.max(1, Math.floor(width / 220))
                        columnSpacing: 12
                        rowSpacing: 12
                        Repeater {
                            model: root.presets
                            delegate: Rectangle {
                                id: card
                                required property var modelData
                                objectName: "preset:" + modelData.id
                                Layout.fillWidth: true
                                implicitHeight: column.implicitHeight + 20
                                radius: Theme.metrics.radiusSmall
                                color: Theme.colors.card
                                border.color: Theme.colors.surfaceBorder
                                ColumnLayout {
                                    id: column
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 6
                                    PresetThumbnail {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: width * 0.6
                                        preview: Shell.presetPreview(card.modelData.id)
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: card.modelData.name
                                        elide: Text.ElideRight
                                        color: Theme.colors.text
                                        font.family: Theme.fonts.ui
                                        font.pixelSize: Math.round(13 * Theme.textScale)
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: card.modelData.description
                                        wrapMode: Text.WordWrap
                                        maximumLineCount: 3
                                        elide: Text.ElideRight
                                        color: Theme.colors.textSecondary
                                        font.family: Theme.fonts.ui
                                        font.pixelSize: Math.round(11 * Theme.textScale)
                                    }
                                    Button {
                                        objectName: "try:" + card.modelData.id
                                        text: qsTr("Try it")
                                        // Each card's button says which look it tries.
                                        Accessible.name: qsTr("Try %1").arg(card.modelData.name)
                                        enabled: Shell.canEdit
                                        onClicked: {
                                            if (Shell.applyPreset(card.modelData.id, []))
                                                root.noteTrial(qsTr("On trial: keep it from the bar at the top, or it goes back."))
                                            else
                                                root.message = qsTr("The layout cannot be changed now.")
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Start: at sign-in, only on the user's word. Scrolls on a small
            // screen or at a large text size.
            ScrollView {
                id: startScroll
                objectName: "startScroll"
                clip: true
                contentWidth: availableWidth
                Keys.onPressed: (event) => root.pageKeyIn(startInView, event)
                ColumnLayout {
                    width: startScroll.availableWidth
                    spacing: 10
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Start µShellNT when you sign in")
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(15 * Theme.textScale)
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        // No Windows' settings to point to where the desktop session decides.
                        visible: !root.autostart || root.autostart.state !== "unavailable"
                        text: qsTr("It does not unless you say so here. You can change your mind at any time, here or in Windows' settings (Apps - Startup).")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    Text {
                        objectName: "autostartState"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: root.autostart ? root.autostartText(root.autostart.state) : ""
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                    }
                    RowLayout {
                        spacing: 8
                        Button {
                            objectName: "autostartOn"
                            text: qsTr("Start when I sign in")
                            highlighted: true
                            visible: root.autostart && root.autostart.state === "disabled"
                            enabled: root.autostart && !root.autostart.busy
                            onClicked: root.autostart.request()
                        }
                        Button {
                            objectName: "autostartOff"
                            text: qsTr("Do not start when I sign in")
                            visible: root.autostart && root.autostart.state === "enabled"
                            enabled: root.autostart && !root.autostart.busy
                            onClicked: root.autostart.disable()
                        }
                        Button {
                            objectName: "startupSettings"
                            text: qsTr("Open Startup settings…")
                            visible: root.autostart && root.autostart.state === "disabled-by-user"
                            onClicked: Shell.openSettingsPage("ms-settings:startupapps")
                        }
                    }
                    Text {
                        objectName: "autostartError"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: text.length > 0
                        text: root.autostart && root.autostart.error ? qsTr("Windows said: %1").arg(root.autostart.error) : ""
                        color: Theme.colors.error
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }

                    // Next to Windows' taskbar, or instead of it: next to
                    // it until the user says otherwise; hiding it is on
                    // trial (Keep / Back), showing it again is at once.
                    Text {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        visible: Shell.platform === "windows"
                        text: qsTr("Windows' taskbar")
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(15 * Theme.textScale)
                        font.weight: Font.DemiBold
                    }
                    Text {
                        objectName: "taskbarState"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: Shell.platform === "windows"
                        text: Shell.replacesTaskbar
                              ? qsTr("µShellNT's bars take its place: Windows' taskbar is hidden while µShellNT runs, and comes back when it ends.")
                              : qsTr("µShellNT's bars run next to it: Windows' taskbar stays as it is.")
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                    }
                    Text {
                        objectName: "taskbarFixed"
                        Layout.fillWidth: true
                        visible: Shell.platform === "windows" && root.isFixed("replaceTaskbar")
                        text: qsTr("Set by your organisation")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    RowLayout {
                        spacing: 8
                        visible: Shell.platform === "windows" && !root.isFixed("replaceTaskbar")
                        Button {
                            objectName: "replaceTaskbar"
                            text: qsTr("Hide Windows' taskbar")
                            Accessible.description: qsTr("µShellNT's bars take its place; on trial, back by itself unless you keep it")
                            visible: !Shell.replacesTaskbar
                            enabled: Shell.canEdit && !Shell.kiosk
                            onClicked: {
                                const why = Shell.setReplacesTaskbar(true)
                                if (why !== "")
                                    root.message = why
                                else
                                    root.noteTrial(qsTr("On trial: keep it from the bar at the top, or Windows' taskbar comes back."))
                            }
                        }
                        Button {
                            objectName: "keepTaskbar"
                            text: qsTr("Show Windows' taskbar again")
                            visible: Shell.replacesTaskbar
                            enabled: Shell.canEdit && !Shell.kiosk
                            onClicked: root.message = Shell.setReplacesTaskbar(false)
                        }
                    }

                    // The other screens: the default layout's bars are on the
                    // main screen; asked once here while more than one
                    // screen is connected (Shell.otherScreensAsked). Every
                    // screen is on trial; either answer ends the question.
                    Text {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        visible: Shell.otherScreensAsked
                        text: qsTr("Other screens")
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(15 * Theme.textScale)
                        font.weight: Font.DemiBold
                    }
                    Text {
                        objectName: "otherScreensState"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: Shell.otherScreensAsked
                        text: qsTr("µShellNT's bars are on the main screen. They can go on every screen, now and on screens plugged in later.")
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                    }
                    RowLayout {
                        spacing: 8
                        visible: Shell.otherScreensAsked
                        Button {
                            objectName: "otherScreensAll"
                            text: qsTr("Show the bars on every screen")
                            Accessible.description: qsTr("On trial, back to the main screen by itself unless you keep it")
                            enabled: Shell.canEdit && !Shell.kiosk
                            onClicked: {
                                const why = Shell.answerOtherScreens(true)
                                if (why !== "")
                                    root.message = why
                                else
                                    root.noteTrial(qsTr("On trial: keep it from the bar at the top, or the bars go back to the main screen."))
                            }
                        }
                        Button {
                            objectName: "otherScreensPrimary"
                            text: qsTr("Only this screen")
                            Accessible.description: qsTr("The bars stay on the main screen; a bar's menu changes it later")
                            enabled: Shell.canEdit && !Shell.kiosk
                            onClicked: root.message = Shell.answerOtherScreens(false)
                        }
                    }

                    // The shell's language: Windows' display language unless
                    // the user picks another (the layout's "language").
                    Text {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        text: qsTr("Language")
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(15 * Theme.textScale)
                        font.weight: Font.DemiBold
                    }
                    RowLayout {
                        spacing: 8
                        ComboBox {
                            id: languagePicker
                            objectName: "language"
                            Accessible.name: qsTr("Language")
                            // The first entry follows Windows; then each language
                            // in its own words.
                            readonly property var choices: [{ code: "", name: qsTr("As Windows (%1)").arg(root.languageName(Language.windowsLanguage())) }]
                                .concat(Language.languages())
                            Layout.preferredWidth: 260
                            model: choices.map(c => c.name)
                            currentIndex: Math.max(0, choices.findIndex(c => c.code === Language.setting))
                            enabled: Shell.canEdit && !root.isFixed("language")
                            Accessible.description: root.isFixed("language") ? qsTr("Set by your organisation") : displayText
                            onActivated: index => {
                                const why = Language.set(choices[index].code)
                                root.message = why === "" ? "" : qsTr("The language cannot be changed now.")
                            }
                        }
                        Text {
                            objectName: "languageFixed"
                            visible: root.isFixed("language")
                            text: qsTr("Set by your organisation")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("Plugins from others show their own words when they carry a translation.")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                }
            }

            // What is missing.
            ColumnLayout {
                id: missingPage
                spacing: 8
                // What plugins asked for that only the user can give: at
                // most half the page, scrolling past that (many plugins,
                // a large text size), so the rest of the page stays.
                ScrollView {
                    id: needsScroll
                    objectName: "needsScroll"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(needsColumn.implicitHeight, missingPage.height / 2)
                    visible: root.needs.length > 0
                    clip: true
                    contentWidth: availableWidth
                    Keys.onPressed: (event) => root.pageKeyIn(needsInView, event)
                    ColumnLayout {
                        id: needsColumn
                        width: needsScroll.availableWidth
                        spacing: 8
                        Repeater {
                            model: root.needs
                            delegate: Rectangle {
                                id: need
                                required property var modelData
                                objectName: "need:" + modelData.kind + (modelData.detail ? ":" + modelData.detail : "")
                                // A required key's field is open under the row.
                                property bool keyOpen: false
                                Layout.fillWidth: true
                                implicitHeight: needRow.implicitHeight + 16 + (keyOpen ? keyForm.implicitHeight + 8 : 0)
                                radius: Theme.metrics.radiusSmall
                                color: Theme.colors.card
                                border.color: Theme.colors.surfaceBorder
                                RowLayout {
                                    id: needRow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 8
                                    spacing: 8
                                    Text {
                                        objectName: "needText"
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        text: root.needText(need.modelData)
                                        color: Theme.colors.text
                                        font.family: Theme.fonts.ui
                                        font.pixelSize: Math.round(12 * Theme.textScale)
                                    }
                                    // Windows asks the user itself, once: the
                                    // notification listener's own question.
                                    Button {
                                        objectName: "askWindows"
                                        visible: need.modelData.kind === "notifications" && need.modelData.state === "not-asked"
                                        text: qsTr("Allow…")
                                        onClicked: {
                                            NotificationCenter.requestAccess()
                                            askedTimer.restart()
                                        }
                                    }
                                    Button {
                                        objectName: "openSettings"
                                        visible: need.modelData.settings.length > 0
                                        text: qsTr("Open Settings…")
                                        onClicked: Shell.openSettingsPage(need.modelData.settings)
                                    }
                                    // A plugin the user turned off: the plugin
                                    // list, where its switch is.
                                    Button {
                                        objectName: "openPanel"
                                        visible: String(need.modelData.open || "").startsWith("panel:")
                                        text: qsTr("Open the plugin list…")
                                        onClicked: Shell.openPanel(String(need.modelData.open).slice(6))
                                    }
                                    // A required key: its field, here.
                                    Button {
                                        objectName: "giveKey"
                                        visible: String(need.modelData.open || "").startsWith("secrets:")
                                        text: need.keyOpen ? qsTr("Hide") : qsTr("Give the key…")
                                        onClicked: need.keyOpen = !need.keyOpen
                                    }
                                }
                                SecretsForm {
                                    id: keyForm
                                    objectName: "keyForm"
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: needRow.bottom
                                    anchors.margins: 8
                                    visible: need.keyOpen
                                    plugin: need.keyOpen ? String(need.modelData.open).slice(8) : ""
                                    // Saved: the row goes (refresh() leaves out what is given).
                                    onSaved: root.refresh()
                                }
                            }
                        }
                    }
                }
                Item { // keeps the buttons at the bottom without the text
                    Layout.fillHeight: true
                    visible: root.missingText === ""
                }
                ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: root.missingText !== ""
                    clip: true
                    TextArea {
                        objectName: "missing"
                        Accessible.name: qsTr("What is missing")
                        readOnly: true
                        wrapMode: TextEdit.WordWrap
                        text: root.missingText
                        color: Theme.colors.text
                        font.family: Theme.fonts.mono
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        background: null
                    }
                }
                RowLayout {
                    Button {
                        text: qsTr("Look again")
                        onClicked: root.refresh()
                    }
                    Button {
                        objectName: "report"
                        text: qsTr("Report a problem…")
                        onClicked: {
                            const path = Shell.reportProblem()
                            root.message = path ? qsTr("The report is in %1.").arg(path) : qsTr("The report could not be written.")
                        }
                    }
                }
            }

            // Keys.
            ListView {
                objectName: "keys"
                clip: true
                // Reachable with Tab, then the arrows go through the list.
                activeFocusOnTab: true
                keyNavigationEnabled: true
                Accessible.name: qsTr("Keys")
                Accessible.role: Accessible.List
                model: keysModel
                section.property: "group"
                section.delegate: Text {
                    required property string section
                    topPadding: 10
                    bottomPadding: 4
                    text: section
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(14 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                delegate: RowLayout {
                    id: keyRow
                    required property string keys
                    required property string what
                    width: ListView.view.width
                    spacing: 12
                    // Narrator reads the key with what it does.
                    Accessible.role: Accessible.ListItem
                    Accessible.name: keyRow.keys + ": " + keyRow.what
                    Rectangle {
                        Layout.preferredWidth: Math.max(keyText.implicitWidth + 12, 200)
                        implicitHeight: keyText.implicitHeight + 6
                        radius: 4
                        color: Theme.colors.card
                        border.color: Theme.colors.surfaceBorder
                        Text {
                            id: keyText
                            anchors.left: parent.left
                            anchors.leftMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            text: keyRow.keys
                            color: Theme.colors.text
                            font.family: Theme.fonts.mono
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: keyRow.what
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                }
            }

            // About: the version, Qt under the LGPL-3.0, the licence texts.
            ColumnLayout {
                id: aboutPage
                spacing: 8
                // The version, where it came from, the notices and a button
                // per licence: all of it in sight while the licence text
                // below keeps five lines; with a large text size at most
                // half the page, scrolling past that.
                ScrollView {
                    id: aboutTopScroll
                    objectName: "aboutTopScroll"
                    Layout.fillWidth: true
                    Layout.preferredHeight: root.licences.length > 0
                                            ? Math.min(aboutTop.implicitHeight,
                                                       aboutPage.height - Math.min(aboutPage.height / 2,
                                                                                   aboutPage.spacing + Math.round(72 * Theme.textScale)))
                                            : Math.min(aboutTop.implicitHeight, aboutPage.height)
                    clip: true
                    contentWidth: availableWidth
                    Keys.onPressed: (event) => root.pageKeyIn(aboutInView, event)
                    ColumnLayout {
                        id: aboutTop
                        width: aboutTopScroll.availableWidth
                        spacing: 8
                        Text {
                            objectName: "version"
                            Layout.fillWidth: true
                            text: qsTr("µShellNT %1 (plugin API %2)").arg(Shell.version).arg(Shell.apiVersion)
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(14 * Theme.textScale)
                            font.weight: Font.DemiBold
                        }
                        // The way back (docs/getting-started.md) and where to
                        // report a problem, with the keys in effect now.
                        Text {
                            objectName: "wayBack"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: {
                                const cc = root.keyOf("controlCenter")
                                return cc ? qsTr("To get Windows' taskbar back: Win+R, then ushellnt restore-taskbar - or Quit µShellNT in the Control Center (%1).").arg(cc)
                                          : qsTr("To get Windows' taskbar back: Win+R, then ushellnt restore-taskbar - or Quit µShellNT in the Control Center.")
                            }
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Text {
                            objectName: "reportWhere"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: {
                                const bug = root.keyOf("bugReport")
                                return bug ? qsTr("Something wrong? \"Report a problem…\" is in a bar's right-click menu and the search, or press %1; it saves a folder and sends nothing.").arg(bug)
                                           : qsTr("Something wrong? \"Report a problem…\" is in a bar's right-click menu and the search; it saves a folder and sends nothing.")
                            }
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        // Where it came from, as the Microsoft Store tells it, and
                        // the Store's own buttons. A build of one's own shows
                        // nothing here; the licence limits nothing either way.
                        RowLayout {
                            id: storeRow
                            objectName: "storeRow"
                            readonly property QtObject licence: Shell.storeLicence
                            readonly property string licenceState: licence ? licence.state : ""
                            Layout.fillWidth: true
                            spacing: 8
                            // The GitHub edition never shows Store lines (no Rate, no Buy).
                            visible: Shell.edition === "store" && licenceState !== "" && licenceState !== "none"
                            Text {
                                objectName: "storeState"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: {
                                    const l = storeRow.licence
                                    if (!l)
                                        return ""
                                    let line = ""
                                    switch (storeRow.licenceState) {
                                    case "full":
                                        line = qsTr("From the Microsoft Store.")
                                        break
                                    case "trial":
                                        line = l.trialDays < 0
                                                ? qsTr("From the Microsoft Store - a trial.")
                                                : qsTr("From the Microsoft Store - trial: %n day(s) left.", "", l.trialDays)
                                        break
                                    case "inactive":
                                        line = qsTr("Licence not active, the Microsoft Store says. µShellNT works as before.")
                                        break
                                    case "sideloaded":
                                        line = qsTr("Installed from a package outside the Microsoft Store.")
                                        break
                                    case "unavailable":
                                        line = qsTr("The Microsoft Store could not be asked about the licence just now.")
                                        break
                                    }
                                    if (l.updates > 0)
                                        line += " " + qsTr("Updates waiting - the Store installs them.")
                                    return line
                                }
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                            }
                            Button {
                                objectName: "storeRate"
                                text: qsTr("Rate in the Store")
                                visible: storeRow.licence ? storeRow.licence.canRate : false
                                enabled: storeRow.licence ? !storeRow.licence.busy : false
                                onClicked: storeRow.licence.rate(storeRow)
                            }
                            Button {
                                objectName: "storeBuy"
                                text: qsTr("Buy in the Store")
                                highlighted: true
                                visible: storeRow.licence ? storeRow.licence.canBuy : false
                                enabled: storeRow.licence ? !storeRow.licence.busy : false
                                onClicked: storeRow.licence.buy(storeRow)
                            }
                        }
                        // The GitHub edition: where it came from, in its own words.
                        Text {
                            objectName: "editionLine"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            visible: Shell.edition === "github"
                            text: qsTr("The GitHub edition: a zip from the project's releases, not signed, updated by hand. It has a few features the Microsoft Store's edition leaves out.")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Text {
                            objectName: "qtNotice"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            textFormat: Text.StyledText
                            text: qsTr("This program uses Qt %1 under the LGPL-3.0. Its source: %2")
                                  .arg(Shell.qtVersion)
                                  .arg("<a href=\"" + Shell.qtSourceUrl + "\">" + Shell.qtSourceUrl + "</a>")
                            linkColor: Theme.colors.accent
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                            onLinkActivated: link => Qt.openUrlExternally(link)
                            HoverHandler { cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: root.licences.length > 0
                                  ? qsTr("µShellNT is free software under the MPL-2.0. The licences it ships with:")
                                  : qsTr("µShellNT is free software under the MPL-2.0. Its licence texts were not found next to the program.")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            Repeater {
                                model: root.licences
                                delegate: Button {
                                    required property var modelData
                                    objectName: "licence:" + modelData.name
                                    text: modelData.name
                                    checkable: true
                                    autoExclusive: true // a click on the shown one leaves it chosen
                                    checked: root.licencePath === modelData.path
                                    onClicked: root.licencePath = modelData.path
                                }
                            }
                        }
                    }
                }
                ScrollView {
                    objectName: "licenceScroll"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    visible: root.licences.length > 0
                    TextArea {
                        objectName: "licenceText"
                        Accessible.name: qsTr("Licence text")
                        readOnly: true
                        wrapMode: TextEdit.WordWrap
                        text: root.licenceText
                        color: Theme.colors.text
                        font.family: Theme.fonts.mono
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        background: null
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                objectName: "message"
                wrapMode: Text.WordWrap
                text: root.message
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            Button {
                objectName: "close"
                text: qsTr("Close")
                highlighted: true
                onClicked: Shell.closePanel(root.pluginId)
            }
        }
    }
}
