// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// One Settings window (docs/design/2026-12, accepted 2026-12-19): a sidebar
// of pages with a search that finds single settings, a Home page of tiles
// with plain links for people who do not know where something lives, and
// one column of settings per page - the label and a sentence on the left,
// the control on the right. Solid, in the system's font: reading forms over
// glass is tiring. The bar menu and the palette lead here; the old panels
// (presets, fonts, keys, plugins, kiosk) open from their page.
//
//   msg settings [page]  /  Shell.openPanel("ushellnt.panel.settings")
//   pages: home look bars dock start widgets keys windows plugins about
Rectangle {
    id: root
    objectName: "settingsWindow"

    property string pluginId
    property var settings: ({})

    color: Theme.colors.background
    readonly property color card: Theme.colors.card
    readonly property color line: Theme.colors.surfaceBorder
    readonly property color ink: Theme.colors.text
    readonly property color quiet: Theme.colors.textSecondary
    // The theme's interface font: the core resolves it on Windows (a
    // family Windows does not list by its name falls back to its kin, then
    // the system's), where a written-out name fell back to a fixed-width face.
    readonly property string sysFont: Theme.fonts.ui

    implicitWidth: 960
    implicitHeight: 640

    // `msg settings look` leaves the page in the shell's state.
    property string page: {
        const asked = String(Shell.state("settings", "page", "home"))
        return pages.some(p => p.id === asked) ? asked : "home"
    }
    property string query: ""
    // The page asked for from outside (`msg settings look`).
    function show(which) {
        if (pages.some(p => p.id === which))
            page = which
        query = ""
        search.text = ""
    }

    Keys.onEscapePressed: event => {
        if (root.query !== "") {
            search.text = ""
            event.accepted = true
        } else {
            Shell.closePanel(root.pluginId)
        }
    }

    readonly property var pages: [
        { id: "home", name: qsTr("Home") },
        { id: "look", name: qsTr("Look") },
        { id: "bars", name: qsTr("Bars") },
        { id: "dock", name: qsTr("Dock") },
        { id: "start", name: qsTr("Start & search") },
        { id: "widgets", name: qsTr("Widgets") },
        { id: "keys", name: qsTr("Keys & modes") },
        { id: "windows", name: qsTr("Windows") },
        { id: "plugins", name: qsTr("Plugins") },
        { id: "about", name: qsTr("About") }
    ]

    // What search finds: single settings and actions, each on its page.
    readonly property var index: [
        { page: "look", label: qsTr("Theme"), words: "look style skin liquid gloss deckle jig nacre tallow" },
        { page: "look", label: qsTr("Colours"), words: "colour color scheme palette" },
        { page: "look", label: qsTr("Accent colour"), words: "accent highlight windows wallpaper" },
        { page: "look", label: qsTr("Transparency and blur"), words: "glass blur transparent acrylic mica solid" },
        { page: "look", label: qsTr("Fonts"), words: "font typeface text" },
        { page: "look", label: qsTr("Presets: a whole look in one click"), words: "preset desktop layout" },
        { page: "bars", label: qsTr("Arrange the bars"), words: "edit move drag widget order" },
        { page: "bars", label: qsTr("Add a widget"), words: "widget add remove" },
        { page: "bars", label: qsTr("Hide a bar automatically"), words: "autohide hide" },
        { page: "bars", label: qsTr("Lock the bars"), words: "lock" },
        { page: "dock", label: qsTr("Magnify icons on hover"), words: "magnify zoom grow hover" },
        { page: "dock", label: qsTr("Dock size and icons"), words: "size height icon" },
        { page: "dock", label: qsTr("Pin an app"), words: "pin taskbar drag" },
        { page: "start", label: qsTr("Search: its keys and what it finds"), words: "search run launcher palette lens find alt space" },
        { page: "start", label: qsTr("Start button opens this search"), words: "start menu button launcher" },
        { page: "start", label: qsTr("Files in the search"), words: "files index documents folder" },
        { page: "start", label: qsTr("Recent list in the search"), words: "recent history privacy last used" },
        { page: "start", label: qsTr("Get apps"), words: "install winget store" },
        { page: "keys", label: qsTr("Keyboard shortcuts"), words: "keys hotkey shortcut" },
        { page: "keys", label: qsTr("Do not disturb"), words: "focus notifications quiet dnd" },
        { page: "keys", label: qsTr("Game, cinema and presentation modes"), words: "mode game cinema presentation" },
        { page: "keys", label: qsTr("Scratchpads"), words: "scratchpad dropdown quake terminal drop in" },
        { page: "windows", label: qsTr("Replace Windows' taskbar"), words: "taskbar explorer hide replace" },
        { page: "windows", label: qsTr("Start when I sign in"), words: "autostart startup login sign in boot" },
        { page: "windows", label: qsTr("Welcome and tour"), words: "welcome tour help start" },
        { page: "plugins", label: qsTr("Plugins and what they may do"), words: "plugin extension permission" },
        { page: "plugins", label: qsTr("Kiosk mode"), words: "kiosk lock down" },
        { page: "plugins", label: qsTr("Report a problem"), words: "bug crash log report" },
        { page: "about", label: qsTr("Version"), words: "version about edition licence" }
    ]
    readonly property var found: {
        const words = query.trim().toLowerCase().split(/\s+/).filter(w => w)
        if (words.length === 0)
            return []
        return index.filter(e => {
            const hay = (e.label + " " + e.words + " " + pages.find(p => p.id === e.page).name).toLowerCase()
            return words.every(w => hay.indexOf(w) >= 0)
        })
    }

    // What the administrator's policy sets (Shell.policy): shown, not
    // changed, and said so in place of the setting's sentence. A layout
    // locked by the policy holds every choice about the bars and the look.
    readonly property var fixed: Shell.policy.fixed || []
    readonly property bool lockedByPolicy: fixed.indexOf("locked") >= 0
    function isFixed(key) { return root.lockedByPolicy || root.fixed.indexOf(key) >= 0 }

    // The bars of the layout (Shell.bars), read again when the layout changes.
    readonly property var bars: Shell.layoutRevision >= 0 ? Shell.bars() : []
    readonly property var dock: bars.find(b => b.plugin === "ushellnt.dock") || null
    function edgeName(edge) {
        return ({ top: qsTr("at the top"), bottom: qsTr("at the bottom"), left: qsTr("on the left"), right: qsTr("on the right") })[edge] || edge
    }
    function themeName() {
        const t = Shell.themeSwatches().find(s => s.current)
        return t ? t.name : Theme.id
    }

    // --- the parts ----------------------------------------------------------

    component Heading: Text {
        color: root.ink
        font.family: root.sysFont
        font.pixelSize: 26
        font.weight: Font.DemiBold
    }
    component Caps: Text {
        Layout.topMargin: 14
        color: root.quiet
        font.family: root.sysFont
        font.pixelSize: 11
        font.weight: Font.DemiBold
        font.letterSpacing: 1.2
        font.capitalization: Font.AllUppercase
    }
    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: root.quiet
        font.family: root.sysFont
        font.pixelSize: 13
    }
    component Card: Rectangle {
        Layout.fillWidth: true
        radius: 7
        color: root.card
        border.color: root.line
        default property alias rows: rowsColumn.data
        implicitHeight: rowsColumn.implicitHeight
        ColumnLayout {
            id: rowsColumn
            width: parent.width
            spacing: 0
        }
    }
    // One setting: its name and a sentence on the left, its control right.
    // One of the search's own switches, kept in the shell's state.
    component SearchSwitch: SettingRow {
        id: searchRow
        property string key
        property bool usual: true
        signal chosen(bool on)
        Switch {
            objectName: "search:" + searchRow.key
            Accessible.name: searchRow.label
            checked: String(Shell.stateRevision >= 0 ? Shell.state("search", searchRow.key, searchRow.usual) : "") === "true"
            onToggled: {
                Shell.setState("search", searchRow.key, checked)
                searchRow.chosen(checked)
            }
        }
    }
    // The search's keys now ("" for none), the usual ones, and whether the
    // usual ones are another program's (core/host/host.cpp, syncShortcuts).
    property int keysRead: 0
    readonly property var searchKeys: {
        void [keysRead, Shell.layoutRevision, root.page]
        for (const line of String(Shell.command(["shortcuts", "tsv"]).output || "").split("\n")) {
            const f = line.split("\t")
            if (f[0] === "palette")
                return { now: f[4], usual: f[5], taken: f[8] === "spare" }
        }
        return { now: "", usual: "", taken: false }
    }

    component SettingRow: Item {
        id: row
        property string label
        property string sentence
        property bool last: false
        property bool fixed: false // by the administrator's policy
        default property alias control: controlBox.data
        Layout.fillWidth: true
        implicitHeight: Math.max(52, words.implicitHeight + 20)
        ColumnLayout {
            id: words
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.right: controlBox.left
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                Layout.fillWidth: true
                text: row.label
                wrapMode: Text.WordWrap
                color: root.ink
                font.family: root.sysFont
                font.pixelSize: 14
            }
            Text {
                Layout.fillWidth: true
                visible: text !== ""
                text: row.fixed ? qsTr("Set by your organisation") : row.sentence
                wrapMode: Text.WordWrap
                color: root.quiet
                font.family: root.sysFont
                font.pixelSize: 12
            }
        }
        Item {
            id: controlBox
            enabled: !row.fixed
            anchors.right: parent.right
            anchors.rightMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: childrenRect.width
            implicitHeight: childrenRect.height
            width: implicitWidth
            height: implicitHeight
        }
        Rectangle {
            visible: !row.last
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: root.line
        }
    }
    // A plain link: "Change the theme ›" - a button for the keyboard and
    // Narrator, drawn as text.
    component LinkText: AbstractButton {
        id: link
        signal activated()
        property int pixelSize: 13
        property bool bold: false
        property int wrapMode: Text.NoWrap
        onClicked: activated()
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        Accessible.role: Accessible.Link
        Accessible.name: text
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        contentItem: Text {
            text: link.text
            wrapMode: link.wrapMode
            color: link.hovered || link.visualFocus ? Theme.colors.accent : root.ink
            font.family: root.sysFont
            font.pixelSize: link.pixelSize
            font.weight: link.bold ? Font.DemiBold : Font.Normal
            font.underline: link.visualFocus
        }
        background: null
    }
    // A miniature of the desktop: the current bars in the current look.
    component Miniature: PresetThumbnail {
        implicitWidth: 180
        implicitHeight: 96
        preview: Shell.layoutRevision >= 0 && Theme.id !== "" ? Shell.presetPreview("") : ({ bars: [] })
    }

    // --- the window ----------------------------------------------------------

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // The sidebar: search, then the pages.
        ColumnLayout {
            Layout.preferredWidth: 250
            Layout.fillWidth: false // its fields fill it, it does not fill the window
            Layout.fillHeight: true
            Layout.margins: 16
            spacing: 4
            TextField {
                id: search
                objectName: "settingsSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search settings")
                font.family: root.sysFont
                font.pixelSize: 13
                onTextChanged: root.query = text
                Accessible.name: qsTr("Search settings")
                Component.onCompleted: forceActiveFocus()
            }
            Item { implicitHeight: 8 }
            Repeater {
                model: root.pages
                delegate: ItemDelegate {
                    required property var modelData
                    objectName: "page:" + modelData.id
                    Layout.fillWidth: true
                    implicitHeight: 36
                    highlighted: root.page === modelData.id && root.query === ""
                    onClicked: root.show(modelData.id)
                    Accessible.name: modelData.name
                    Accessible.selectable: true
                    Accessible.selected: highlighted
                    background: Rectangle {
                        radius: 5
                        color: parent.highlighted ? Qt.alpha(root.ink, 0.09)
                                                  : parent.hovered ? Qt.alpha(root.ink, 0.05) : "transparent"
                        Rectangle {
                            visible: parent.parent.highlighted
                            x: 0; y: 10; width: 3; height: parent.height - 20; radius: 1.5
                            color: Theme.colors.accent
                        }
                    }
                    contentItem: Text {
                        leftPadding: 12
                        text: parent.modelData.name
                        color: root.ink
                        font.family: root.sysFont
                        font.pixelSize: 14
                        font.weight: parent.highlighted ? Font.DemiBold : Font.Normal
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }

        // The page, or what search found.
        ScrollView {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            // The rest of the window, never its content's own width (the
            // page was cut on the right in the VM).
            Layout.minimumWidth: 0
            Layout.preferredWidth: 0
            contentWidth: availableWidth
            clip: true
            Loader {
                id: pageLoader
                objectName: "pageLoader"
                // The page's margins: a Loader of a set width gives its page
                // that width.
                x: 24
                width: scroller.availableWidth - 48
                sourceComponent: root.query !== "" ? searchPage
                    : ({ home: homePage, look: lookPage, bars: barsPage, dock: dockPage, start: startPage,
                         widgets: widgetsPage, keys: keysPage, windows: windowsPage, plugins: pluginsPage,
                         about: aboutPage })[root.page] || homePage
            }
        }
    }

    // --- the pages -----------------------------------------------------------

    Component {
        id: searchPage
        ColumnLayout {
            objectName: "searchPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Search") }
            Note {
                visible: root.found.length === 0
                text: qsTr("Nothing called that. Try another word, or start from Home.")
            }
            Card {
                visible: root.found.length > 0
                Repeater {
                    model: root.found
                    delegate: ItemDelegate {
                        required property var modelData
                        required property int index
                        objectName: "found:" + modelData.label
                        Layout.fillWidth: true
                        implicitHeight: 48
                        onClicked: root.show(modelData.page)
                        contentItem: RowLayout {
                            Text {
                                Layout.fillWidth: true
                                text: parent.parent.modelData.label
                                color: root.ink
                                font.family: root.sysFont
                                font.pixelSize: 14
                            }
                            Text {
                                text: root.pages.find(p => p.id === parent.parent.modelData.page).name + " ›"
                                color: root.quiet
                                font.family: root.sysFont
                                font.pixelSize: 12
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: homePage
        ColumnLayout {
            objectName: "homePage"
            spacing: 10
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Home") }
            Note { text: qsTr("Everything µShellNT can change is here. Not sure where? Start from a tile, or search.") }
            Card {
                Layout.topMargin: 6
                RowLayout {
                    Layout.fillWidth: true
                    Layout.margins: 14
                    spacing: 18
                    Miniature { objectName: "homeMiniature" }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Text {
                            text: qsTr("Your desktop now")
                            color: root.ink
                            font.family: root.sysFont
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                        }
                        Note {
                            text: [root.themeName()].concat(root.bars.map(b => b.name + " " + root.edgeName(b.edge))).join(" · ")
                        }
                        Note {
                            text: (Shell.replacesTaskbar ? qsTr("Replaces Windows' taskbar") : qsTr("Next to Windows' taskbar"))
                                  + (Shell.autostart && Shell.autostart.state === "enabled" ? " · " + qsTr("starts when you sign in") : "")
                        }
                    }
                    Button {
                        objectName: "tryALook"
                        text: qsTr("Try a look…")
                        highlighted: true
                        onClicked: Shell.openPanel("ushellnt.panel.presets")
                    }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                columns: width > 600 ? 3 : 2
                rowSpacing: 14
                columnSpacing: 14
                Repeater {
                    model: [
                        { title: qsTr("Look"), page: "look", links: [
                            { text: qsTr("Change the theme"), page: "look" },
                            { text: qsTr("Accent and transparency"), page: "look" },
                            { text: qsTr("Fonts"), panel: "ushellnt.panel.fonts" } ] },
                        { title: qsTr("Bars"), page: "bars", links: [
                            { text: qsTr("Add a widget"), edit: true },
                            { text: qsTr("Arrange the bars"), edit: true },
                            { text: qsTr("Settings of each bar", "a short link"), page: "bars" } ] },
                        { title: qsTr("Dock"), page: "dock", links: [
                            { text: qsTr("Pin an app"), page: "dock" },
                            { text: qsTr("Magnify icons on hover", "a short link on the Dock tile"), page: "dock" },
                            { text: qsTr("Hide automatically"), page: "dock" } ] },
                        { title: qsTr("Start & search"), page: "start", links: [
                            { text: qsTr("Search", "a short link on the Start & search tile"), page: "start" },
                            { text: qsTr("Get apps"), panel: "ushellnt.panel.getapps" },
                            { text: qsTr("Plugins"), page: "plugins" } ] },
                        { title: qsTr("Windows"), page: "windows", links: [
                            { text: qsTr("Replace the taskbar", "a short link on the Windows tile"), page: "windows" },
                            { text: qsTr("Start when I sign in"), page: "windows" } ] },
                        { title: qsTr("Keys & modes"), page: "keys", links: [
                            { text: qsTr("Keyboard shortcuts"), panel: "ushellnt.panel.keys" },
                            { text: qsTr("Game and film modes"), page: "keys" } ] }
                    ]
                    delegate: Rectangle {
                        id: tile
                        required property var modelData
                        objectName: "tile:" + modelData.page
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignTop
                        implicitHeight: tileColumn.implicitHeight + 28
                        radius: 8
                        color: root.card
                        border.color: root.line
                        ColumnLayout {
                            id: tileColumn
                            x: 16
                            y: 14
                            width: parent.width - 32
                            spacing: 10
                            LinkText {
                                text: tile.modelData.title
                                pixelSize: 15
                                bold: true
                                onActivated: root.show(tile.modelData.page)
                            }
                            Repeater {
                                model: tile.modelData.links
                                delegate: LinkText {
                                    required property var modelData
                                    objectName: "homeLink:" + (modelData.panel || (modelData.edit ? "edit" : modelData.page))
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: modelData.text + "\u00a0›"
                                    onActivated: {
                                        if (modelData.panel)
                                            Shell.openPanel(modelData.panel)
                                        else if (modelData.edit && Shell.canEdit) {
                                            // Out of the way of the bars, as the pages' Arrange… do.
                                            Shell.editMode = true
                                            Shell.closePanel(root.pluginId)
                                        }
                                        else // locked: Bars says so
                                            root.show(modelData.page || "bars")
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    objectName: "undoRow"
                    label: qsTr("Changed something by mistake?")
                    sentence: qsTr("Every change to the look and the bars is one step back.")
                    last: true
                    Button {
                        objectName: "undoLast"
                        text: qsTr("Undo the last change")
                        enabled: Shell.canUndo
                        onClicked: Shell.undo()
                    }
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: lookPage
        ColumnLayout {
            objectName: "lookPage"
            spacing: 8
            readonly property var swatches: Shell.layoutRevision >= 0 && Theme.id !== "" ? Shell.themeSwatches() : []
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Look") }
            Card {
                Layout.topMargin: 6
                RowLayout {
                    Layout.fillWidth: true
                    Layout.margins: 14
                    spacing: 18
                    Miniature {}
                    Note {
                        text: qsTr("Changes show here and on the desktop at once; Undo on Home takes them back.")
                    }
                }
            }
            Caps { text: qsTr("Theme") }
            Note {
                objectName: "themeFixed"
                visible: root.isFixed("theme")
                text: qsTr("Set by your organisation")
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 3
                rowSpacing: 12
                columnSpacing: 12
                Repeater {
                    model: parent.parent.swatches
                    delegate: AbstractButton {
                        id: swatch
                        required property var modelData
                        objectName: "theme:" + modelData.id
                        readonly property var c: Theme.dark ? modelData.dark : modelData.light
                        readonly property bool current: Theme.id === modelData.id
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        implicitHeight: 84
                        enabled: Shell.canEdit && !root.isFixed("theme")
                        opacity: enabled || current ? 1 : 0.5
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: modelData.name
                        // Checked as the button it is: a button writes its own
                        // state over Accessible.checked.
                        checkable: true
                        checked: current
                        onClicked: {
                            Shell.setLook("theme", modelData.id)
                            checked = Qt.binding(() => swatch.current) // the click changed it by itself
                        }
                        background: Rectangle {
                            radius: 7
                            color: root.card
                            border.width: swatch.current ? 2 : 1
                            border.color: swatch.current ? Theme.colors.accent : root.line
                        }
                        contentItem: ColumnLayout {
                            spacing: 8
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: 34
                                radius: 5
                                color: swatch.c.background || swatch.c.surface || root.quiet
                                border.color: Qt.alpha(root.ink, 0.12)
                                Rectangle {
                                    x: 10; anchors.verticalCenter: parent.verticalCenter
                                    width: 42; height: 8; radius: 4
                                    color: swatch.c.text || root.ink
                                }
                                Rectangle {
                                    anchors.right: parent.right; anchors.rightMargin: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 12; height: 12; radius: 6
                                    color: swatch.c.accent || Theme.colors.accent
                                }
                            }
                            Text {
                                text: swatch.modelData.name
                                color: root.ink
                                font.family: root.sysFont
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                            }
                        }
                        leftPadding: 10
                        rightPadding: 10
                        topPadding: 10
                        bottomPadding: 8
                    }
                }
            }
            Caps { text: qsTr("Colours") }
            Card {
                SettingRow {
                    objectName: "accentRow"
                    label: qsTr("Accent colour")
                    sentence: qsTr("The theme's own, Windows' accent, or the wallpaper's.")
                    fixed: root.isFixed("accent")
                    ComboBox {
                        objectName: "accentChoice"
                        Accessible.name: qsTr("Accent colour")
                        implicitWidth: 190
                        enabled: Shell.canEdit
                        textRole: "text"
                        valueRole: "value"
                        model: [
                            { value: "theme", text: qsTr("The theme's") },
                            { value: "system", text: qsTr("Windows' accent") },
                            { value: "wallpaper", text: qsTr("From the wallpaper") }
                        ]
                        // A colour of its own (the policy's, a preset's): shown as it is written.
                        readonly property string accent: Shell.layoutRevision >= 0 ? (Shell.lookValue("accent") || "theme") : "theme"
                        currentIndex: ["theme", "system", "wallpaper"].indexOf(accent)
                        displayText: currentIndex < 0 ? accent : currentText
                        onActivated: Shell.setLook("accent", currentValue)
                    }
                }
                SettingRow {
                    label: qsTr("Blur behind the bars")
                    fixed: root.isFixed("backdrop")
                    sentence: qsTr("Windows' own blur under the glass; off draws it, lighter on old graphics.")
                    Switch {
                        objectName: "blurBehind"
                        Accessible.name: qsTr("Blur behind the bars")
                        enabled: Shell.canEdit
                        checked: Shell.layoutRevision >= 0 && Shell.lookValue("backdrop") !== "drawn"
                        onToggled: Shell.setLook("backdrop", checked ? "system" : "drawn")
                    }
                }
                SettingRow {
                    label: qsTr("Fonts")
                    sentence: qsTr("The shell's interface and code fonts.")
                    Button {
                        text: qsTr("Fonts…")
                        onClicked: Shell.openPanel("ushellnt.panel.fonts")
                    }
                }
                SettingRow {
                    label: qsTr("Presets")
                    sentence: qsTr("A whole look in one click, or one part of it; your tweaks stay on top.")
                    last: true
                    Button {
                        text: qsTr("Presets…")
                        onClicked: Shell.openPanel("ushellnt.panel.presets")
                    }
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    // One bar's settings: what people look for first, then the bar's own.
    component BarForms: ColumnLayout {
        id: forms
        property var bar: null
        // Locked by the user: the switch above says it. By the policy: each
        // field does (SettingsForm's "fixed").
        enabled: Shell.canEdit || root.lockedByPolicy
        function held(fields) {
            return root.lockedByPolicy ? fields.map(f => Object.assign({}, f, { fixed: true })) : fields
        }
        spacing: 10
        SettingsForm {
            Layout.fillWidth: true
            visible: fields.length > 0
            fields: forms.bar && Shell.layoutRevision >= 0 ? forms.held(Shell.tweakSettings(forms.bar.window)) : []
            onEdited: (key, value) => Shell.setTweak(forms.bar.window, key, value)
        }
        SettingsForm {
            Layout.fillWidth: true
            fields: forms.bar && Shell.layoutRevision >= 0 ? forms.held(Shell.surfaceSettings(forms.bar.window).filter(f => !f.tweak)) : []
            onEdited: (key, value) => Shell.setSurfaceSetting(forms.bar.window, key, value)
        }
    }

    Component {
        id: barsPage
        ColumnLayout {
            objectName: "barsPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Bars") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Arrange the bars")
                    fixed: root.lockedByPolicy
                    sentence: qsTr("The bars themselves become a surface to drag widgets on; + adds one, × takes it away.")
                    Button {
                        objectName: "arrangeBars"
                        text: qsTr("Arrange…")
                        enabled: Shell.canEdit
                        onClicked: {
                            Shell.editMode = true
                            Shell.closePanel(root.pluginId)
                        }
                    }
                }
                SettingRow {
                    objectName: "lockRow"
                    label: qsTr("Lock the bars")
                    fixed: root.lockedByPolicy
                    sentence: qsTr("Nothing on them moves or changes until you unlock them.")
                    last: true
                    Switch {
                        objectName: "lockBars"
                        Accessible.name: qsTr("Lock the bars")
                        checked: Shell.layoutLocked
                        onToggled: Shell.setLayoutLocked(checked)
                    }
                }
            }
            Repeater {
                model: root.bars.filter(b => b.plugin !== "ushellnt.dock")
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 6
                    Caps { text: modelData.name + " " + root.edgeName(modelData.edge) }
                    Rectangle {
                        Layout.fillWidth: true
                        radius: 7
                        color: root.card
                        border.color: root.line
                        implicitHeight: barForms.implicitHeight + 28
                        BarForms {
                            id: barForms
                            x: 14; y: 14
                            width: parent.width - 28
                            bar: parent.parent.modelData
                        }
                    }
                }
            }
            Note {
                Layout.topMargin: 10
                visible: root.dock !== null
                text: qsTr("The dock's settings are on the Dock page.")
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: dockPage
        ColumnLayout {
            objectName: "dockPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Dock") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Pin an app")
                    sentence: qsTr("Drag a shortcut or a program onto the dock, use Pin to taskbar in Start or File Explorer, or right-click a running app's icon.")
                    last: true
                }
            }
            Note {
                Layout.topMargin: 10
                visible: root.dock === null
                text: qsTr("There is no dock in this layout. A preset with one: Presets on the Look page.")
            }
            Rectangle {
                visible: root.dock !== null
                Layout.fillWidth: true
                Layout.topMargin: 10
                radius: 7
                color: root.card
                border.color: root.line
                implicitHeight: dockForms.implicitHeight + 28
                BarForms {
                    id: dockForms
                    objectName: "dockForms"
                    x: 14; y: 14
                    width: parent.width - 28
                    bar: root.dock
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: startPage
        ColumnLayout {
            objectName: "startPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Start & search") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Search")
                    sentence: qsTr("Apps, windows, files, settings and commands in one list; it works out sums too.")
                    Button {
                        objectName: "openSearch"
                        text: qsTr("Open")
                        onClicked: Shell.command(["palette", "open"])
                    }
                }
                SettingRow {
                    label: qsTr("Its keyboard shortcut")
                    fixed: root.isFixed("shortcuts")
                    // The spare keys: another program has the usual ones.
                    sentence: root.searchKeys.now !== "" && root.searchKeys.taken
                              ? qsTr("Another program has %1, so it opens with these for now.").arg(Shell.keyNames(root.searchKeys.usual))
                              : qsTr("In place of the window's menu, which a right click on a title bar still opens.")
                    Button {
                        objectName: "searchKeys"
                        text: root.searchKeys.now ? Shell.keyNames(root.searchKeys.now) : qsTr("None")
                        Accessible.name: qsTr("Its keyboard shortcut") + ": " + text
                        onClicked: Shell.openPanel("ushellnt.panel.keys")
                    }
                }
                SearchSwitch {
                    key: "startButton"
                    usual: false
                    label: qsTr("Start button opens this search")
                    sentence: qsTr("Windows' menu stays under the Windows key.")
                }
                SearchSwitch {
                    key: "files"
                    label: qsTr("Files")
                    sentence: qsTr("By name, from the index Windows keeps anyway.")
                }
                SearchSwitch {
                    key: "recent"
                    label: qsTr("Show “Recent”")
                    sentence: qsTr("What you opened from the search; the list stays on this computer.")
                    // Off is off: no file's name is kept either.
                    onChosen: on => { if (!on) Shell.setState("palette", "files", "{}") }
                }
                SearchSwitch {
                    key: "web"
                    label: qsTr("Offer “Search the web”")
                    sentence: qsTr("At the very bottom of the list; nothing is sent until you choose it.")
                    last: true
                }
            }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Start")
                    sentence: qsTr("Windows' own Start menu; the Windows key opens it too.")
                    Button {
                        text: qsTr("Open Start")
                        onClicked: Shell.openStartMenu()
                    }
                }
                SettingRow {
                    label: qsTr("Get apps")
                    sentence: qsTr("Find and install apps with winget.")
                    last: true
                    Button {
                        text: qsTr("Get apps…")
                        onClicked: Shell.openPanel("ushellnt.panel.getapps")
                    }
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: widgetsPage
        ColumnLayout {
            objectName: "widgetsPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Widgets") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Add or take away widgets")
                    fixed: root.lockedByPolicy
                    sentence: qsTr("In arranging, + on a bar shows every widget; × takes one away. A widget's own settings: right-click it.")
                    last: true
                    Button {
                        text: qsTr("Arrange…")
                        enabled: Shell.canEdit
                        onClicked: {
                            Shell.editMode = true
                            Shell.closePanel(root.pluginId)
                        }
                    }
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: keysPage
        ColumnLayout {
            objectName: "keysPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Keys & modes") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Keyboard shortcuts")
                    sentence: qsTr("The palette, the Control Center and the rest of the shell's keys.")
                    last: true
                    Button {
                        text: qsTr("Shortcuts…")
                        onClicked: Shell.openPanel("ushellnt.panel.keys")
                    }
                }
            }
            // Scratchpads: an app that drops in over the work with its key
            // and goes away again. The bar's menu lists them once there is
            // one; the first one is made here.
            Caps { text: qsTr("Scratchpads") }
            Card {
                id: padsCard
                objectName: "scratchpadsCard"
                property int revision: 0 // read the list again after an add
                readonly property var pads: revision >= 0 && Shell.layoutRevision >= 0 ? ScratchpadList.list() : []
                Repeater {
                    model: padsCard.pads
                    delegate: SettingRow {
                        required property var modelData
                        objectName: "pad:" + modelData.name
                        label: modelData.name
                        sentence: modelData.key ? qsTr("Key: %1").arg(modelData.key) : qsTr("No key: from the bar's menu")
                        Button {
                            text: parent.parent.modelData.state === "shown" ? qsTr("Put away") : qsTr("Bring it")
                            onClicked: {
                                ScratchpadList.toggle(parent.parent.modelData.name)
                                padsCard.revision++
                            }
                        }
                    }
                }
                SettingRow {
                    objectName: "addPadRow"
                    label: qsTr("Add a scratchpad")
                    fixed: root.isFixed("scratchpads")
                    sentence: padForm.visible ? "" : qsTr("For example a terminal on Ctrl+Alt+T that drops in from the top.")
                    last: !padForm.visible
                    Button {
                        objectName: "addPadButton"
                        visible: !padForm.visible
                        text: qsTr("Add…")
                        enabled: ScratchpadList.canAdd() === ""
                        onClicked: padForm.visible = true
                    }
                }
                ColumnLayout {
                    id: padForm
                    objectName: "padForm"
                    visible: false
                    Layout.fillWidth: true
                    Layout.leftMargin: 14
                    Layout.rightMargin: 14
                    Layout.bottomMargin: 14
                    spacing: 8
                    readonly property var apps: visible ? Services.get("apps", 1, ["installed"], padForm) : null
                    property string said
                    onSaidChanged: if (said !== "") Accessible.announce(said)
                    function why(reason) {
                        switch (reason) {
                        case "": return ""
                        case "name": return qsTr("Give it a name (up to 40 characters).")
                        case "exists": return qsTr("A scratchpad has this name already.")
                        case "what": return qsTr("Choose an app, or the text of a window's title.")
                        case "key": return qsTr("The key is not one key, like Ctrl+Alt+T.")
                        case "place": return qsTr("Choose where it comes from.")
                        case "locked": return qsTr("The bars are locked.")
                        case "kiosk": return qsTr("Not in kiosk mode.")
                        default: return qsTr("This layout cannot be changed.")
                        }
                    }
                    TextField {
                        id: padName
                        objectName: "padName"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Name, e.g. terminal")
                        Accessible.name: qsTr("Name")
                    }
                    ComboBox {
                        id: padApp
                        objectName: "padApp"
                        Layout.fillWidth: true
                        model: padForm.apps ? padForm.apps.installed : null
                        textRole: "name"
                        valueRole: "appId"
                        currentIndex: -1
                        // A list that comes later (the apps are read by another
                        // process) would choose its first row by itself.
                        onModelChanged: currentIndex = -1
                        displayText: currentIndex < 0 ? qsTr("Choose an app…") : currentText
                        Accessible.name: qsTr("App")
                        Accessible.description: displayText
                    }
                    TextField {
                        id: padTitle
                        objectName: "padTitle"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Only a window whose title has… (optional)")
                        Accessible.name: qsTr("Window title")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        TextField {
                            id: padKey
                            objectName: "padKey"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Key, e.g. Ctrl+Alt+T (optional)")
                            Accessible.name: qsTr("Key")
                        }
                        ComboBox {
                            id: padPlace
                            objectName: "padPlace"
                            Layout.preferredWidth: 200
                            Accessible.name: qsTr("Where it comes from")
                            Accessible.description: displayText
                            model: [qsTr("From the top"), qsTr("From the bottom"), qsTr("From the left"),
                                    qsTr("From the right"), qsTr("In the middle")]
                        }
                    }
                    Text {
                        objectName: "padSaid"
                        Layout.fillWidth: true
                        visible: padForm.said !== ""
                        text: padForm.said
                        color: Theme.colors.error
                        font.family: root.sysFont
                        font.pixelSize: 13
                        wrapMode: Text.WordWrap
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignRight
                        spacing: 8
                        Button {
                            text: qsTr("Cancel")
                            onClicked: {
                                padForm.said = ""
                                padForm.visible = false
                            }
                        }
                        Button {
                            objectName: "padSave"
                            text: qsTr("Add")
                            highlighted: true
                            onClicked: {
                                const reason = ScratchpadList.add({
                                    name: padName.text,
                                    app: padApp.currentIndex >= 0 ? padApp.currentValue : "",
                                    title: padTitle.text,
                                    key: padKey.text,
                                    place: ScratchpadList.places()[padPlace.currentIndex]
                                })
                                padForm.said = padForm.why(reason)
                                if (reason === "") {
                                    padName.text = ""
                                    padTitle.text = ""
                                    padKey.text = ""
                                    padApp.currentIndex = -1
                                    padForm.visible = false
                                    padsCard.revision++
                                }
                            }
                        }
                    }
                }
            }
            Caps { text: qsTr("Modes") }
            Card {
                Repeater {
                    model: [
                        { id: "dnd", name: qsTr("Do not disturb"), sentence: qsTr("Notifications wait until you are back.") },
                        { id: "game", name: qsTr("Game mode"), sentence: qsTr("No animations and no notifications while you play.") },
                        { id: "cinema", name: qsTr("Cinema mode"), sentence: qsTr("The bars step aside and the screen stays on.") },
                        { id: "presentation", name: qsTr("Presentation mode"), sentence: Shell.windowsFocus().canHold
                              ? qsTr("Nothing pops up over what you show.")
                              : qsTr("The shell's notifications wait and the screen stays on; Windows' own still show.") }
                    ]
                    delegate: SettingRow {
                        required property var modelData
                        required property int index
                        label: modelData.name
                        sentence: modelData.sentence
                        last: index === 3
                        Switch {
                            objectName: "mode:" + parent.parent.modelData.id
                            Accessible.name: parent.parent.modelData.name
                            checked: Shell.mode === parent.parent.modelData.id
                            onToggled: Shell.setMode(checked ? parent.parent.modelData.id : "")
                        }
                    }
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: windowsPage
        ColumnLayout {
            id: windowsColumn
            objectName: "windowsPage"
            spacing: 8
            property string message: ""
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Windows") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    objectName: "taskbarRow"
                    label: qsTr("Replace Windows' taskbar")
                    fixed: root.isFixed("replaceTaskbar")
                    sentence: qsTr("Windows' taskbar hides while µShellNT runs; on trial for a moment first, keep it from the bar at the top.")
                    Switch {
                        objectName: "replaceTaskbar"
                        Accessible.name: qsTr("Replace Windows' taskbar")
                        enabled: Shell.canEdit && !Shell.kiosk
                        checked: Shell.replacesTaskbar
                        onToggled: windowsColumn.message = Shell.setReplacesTaskbar(checked)
                    }
                }
                SettingRow {
                    label: qsTr("Start when I sign in")
                    sentence: Shell.autostart && Shell.autostart.state === "disabled-by-user"
                              ? qsTr("You turned this off in Windows' settings; only you can turn it on again, there.")
                              : qsTr("µShellNT starts with Windows.")
                    Switch {
                        objectName: "autostart"
                        Accessible.name: qsTr("Start when I sign in")
                        visible: !Shell.autostart || ["enabled", "disabled"].indexOf(Shell.autostart.state) >= 0
                        enabled: Shell.autostart && !Shell.autostart.busy
                        checked: Shell.autostart && Shell.autostart.state === "enabled"
                        onToggled: checked ? Shell.autostart.request() : Shell.autostart.disable()
                    }
                }
                SettingRow {
                    label: qsTr("Welcome and tour")
                    sentence: qsTr("The first start's window again: what is missing, and the keys.")
                    last: true
                    Button {
                        text: qsTr("Welcome…")
                        onClicked: Shell.command(["welcome"])
                    }
                }
            }
            Note {
                visible: text !== ""
                text: windowsColumn.message
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: pluginsPage
        ColumnLayout {
            objectName: "pluginsPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("Plugins") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("Plugins")
                    sentence: qsTr("Every installed plugin, whether it runs, and what it may do, in plain words.")
                    Button {
                        text: qsTr("Plugins…")
                        onClicked: Shell.openPanel("ushellnt.panel.plugins")
                    }
                }
                SettingRow {
                    label: qsTr("Kiosk mode")
                    sentence: qsTr("Only the apps you allow, and a code to leave it.")
                    Button {
                        text: qsTr("Kiosk mode…")
                        onClicked: Shell.openPanel("ushellnt.panel.kiosk")
                    }
                }
                SettingRow {
                    label: qsTr("Report a problem")
                    sentence: qsTr("A folder with what a bug report needs; nothing is sent.")
                    last: true
                    Button {
                        text: qsTr("Report…")
                        onClicked: Shell.reportProblem()
                    }
                }
            }
            Item { implicitHeight: 24 }
        }
    }

    Component {
        id: aboutPage
        ColumnLayout {
            objectName: "aboutPage"
            spacing: 8
            Item { implicitHeight: 24 }
            Heading { text: qsTr("About") }
            Card {
                Layout.topMargin: 6
                SettingRow {
                    label: qsTr("µShellNT %1").arg(Shell.version)
                    sentence: qsTr("%1 edition · Qt %2").arg(Shell.edition).arg(Shell.qtVersion)
                    Button {
                        text: qsTr("About…")
                        onClicked: Shell.command(["welcome", "about"])
                    }
                }
                SettingRow {
                    label: qsTr("Licence")
                    sentence: qsTr("The core is free software under the Mozilla Public License 2.0.")
                    last: true
                }
            }
            Item { implicitHeight: 24 }
        }
    }
}
