// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import UShellNT
import UShellNT.Theme

// The core's layer under every bar: a right click on an empty part of the
// bar opens its menu (edit the bars, task manager, show the desktop, hide
// automatically, lock), as does Shift+F10 on the bar itself and a right
// click on a widget's empty space (Shell.openBarMenu); in edit mode a
// small toolbar - undo, redo, done - floats next to the bar. A finger held
// on an empty part of the bar opens the menu too.
Item {
    id: controls
    objectName: "editControls"
    anchors.fill: parent
    z: -1 // under the surface plugin: only clicks nothing else took arrive here

    // Is there a widget at `p` (in `item`'s coordinates)? Widgets' own tap
    // handlers do not stop the click from reaching this layer too.
    function overWidget(item, p) {
        if (item === controls)
            return false
        if (item.objectName && item.objectName.indexOf("tile:") === 0)
            return true
        for (let i = item.children.length - 1; i >= 0; --i) {
            const c = item.children[i]
            if (!c.visible || c === controls)
                continue
            const q = c.mapFromItem(item, p.x, p.y)
            if (q.x >= 0 && q.y >= 0 && q.x < c.width && q.y < c.height && overWidget(c, q))
                return true
        }
        return false
    }

    // Counted for the tests' failure messages (tst_menus): right clicks this
    // layer heard, and menus it was asked to open.
    property int tapsHeard: 0
    property int menusAsked: 0
    // (Never a finger's tap: Qt gives those to every button's handler.)
    TapHandler {
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
        onTapped: point => {
            controls.tapsHeard++
            if (!controls.overWidget(controls.parent, controls.mapToItem(controls.parent, point.position)))
                controls.openMenuAt(point.position.x, point.position.y, null)
        }
    }
    // A finger held on an empty part of the bar: the same menu (docs/touch.md).
    TouchHold {
        objectName: "barHold"
        onHeld: p => {
            if (!controls.overWidget(controls.parent, controls.mapToItem(controls.parent, p)))
                controls.openMenuAt(p.x, p.y, null)
        }
    }

    // The bar's menu at x, y (this item's coordinates): a right click here,
    // Shell.openBarMenu() from a widget's empty space or a tile without a
    // menu of its own, Shift+F10 on the bar itself. With `back` (from the
    // keyboard) the keyboard returns to that item when the menu closes.
    // Never in kiosk mode: the bars are the kiosk's, not the user's.
    function openMenuAt(x, y, back) {
        controls.menusAsked++
        if (Shell.kiosk)
            return false
        const menu = barMenu.createObject(controls)
        if (!menu)
            return false
        if (back) {
            const win = controls.Window.window
            menu.closed.connect(() => {
                if (back && Shell.keyboardBar === win)
                    back.forceActiveFocus(Qt.PopupFocusReason)
            })
        }
        menu.popup(controls, x, y)
        return true
    }

    // Shift+F10 or the menu key while the bar has the keyboard and no tile
    // has it (the bar itself): the menu at the middle of the bar, on its
    // inner side. Tiles whose widget has no menu send theirs here too.
    readonly property bool barVertical: height > width
    function keyboardMenuAt(item) {
        const it = item || controls
        const p = controls.mapFromItem(it, barVertical ? it.width : it.width / 2, barVertical ? it.height / 2 : 0)
        return controls.openMenuAt(p.x, p.y, it)
    }
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            event.accepted = controls.keyboardMenuAt(null)
        } else if (event.key === Qt.Key_Escape) {
            Shell.giveKeysBack(true)
            event.accepted = true
        }
    }
    // When the bar takes the keyboard and nothing on it has it (no tile
    // takes keys first, or the last one went away), the bar itself does,
    // so Shift+F10 and Esc still work.
    Connections {
        target: controls.Window.window
        ignoreUnknownSignals: true
        function onActiveFocusItemChanged() { Qt.callLater(controls.takeLooseKeys) }
        function onActiveChanged() { Qt.callLater(controls.takeLooseKeys) }
    }
    Connections {
        target: Shell
        function onKeyboardBarChanged() { Qt.callLater(controls.takeLooseKeys) }
    }
    function takeLooseKeys() {
        const win = controls.Window.window
        if (!win || Shell.keyboardBar !== win || Shell.editMode)
            return
        // Not in front yet (the activation comes after Shell.takeKeys()
        // focused its item): no active focus item to read, and taking it
        // here would steal it from that item - asked again once active.
        if (!win.active)
            return
        const now = win.activeFocusItem
        if (now !== null && now !== win.contentItem)
            return
        // Loose because the window came to the front after the widget that
        // took the keyboard was focused (Qt 6.8 on Windows, VM runs 26 and
        // 28: keyboardInTheWindowList "on EditControls" after Win+T): it
        // goes to that widget, not to the bar's own controls.
        const meant = Shell.keysItem()
        if (meant && meant.Window.window === win && meant.visible && meant.enabled)
            meant.forceActiveFocus(Qt.OtherFocusReason)
        else
            controls.forceActiveFocus(Qt.OtherFocusReason)
    }

    Component {
        id: barMenu
        Menu {
            popupType: Popup.Window
            onClosed: destroy(1000)
            // Six entries (docs/design/2026-12, accepted 2026-12-19): this
            // bar, widgets, the theme, the lock, the task manager and the one
            // Settings window, where everything else lives (modes, presets,
            // shortcuts, kiosk, the welcome, about). Scratchpads only once
            // there is one.
            MenuItem {
                objectName: "barSettingsItem"
                text: qsTr("Settings of this bar…")
                enabled: Shell.canEdit
                onTriggered: {
                    barSettings.wanted = true // filled before it measures itself
                    barSettings.openFromMenu(controls)
                }
            }
            MenuItem {
                objectName: "editItem"
                text: Shell.editMode ? qsTr("Done editing") : qsTr("Add a widget…")
                enabled: Shell.canEdit
                onTriggered: Shell.editMode = !Shell.editMode
            }
            // The installed themes, the current one ticked: one click, one
            // undo step, kept in the layout.
            Menu {
                id: themesMenu
                objectName: "themesItem"
                title: qsTr("Theme")
                enabled: Shell.canEdit
                popupType: Popup.Window
                readonly property var list: String(Shell.command(["themes"]).output || "").split("\n")
                                                .filter(l => l).map(l => ({ id: l.split("\t")[0], name: l.split("\t")[1] || l }))
                Instantiator {
                    model: themesMenu.list
                    delegate: MenuItem {
                        required property var modelData
                        objectName: "theme:" + modelData.id
                        text: modelData.name
                        checkable: true
                        // One of them is always on: a click on it does not take the tick away.
                        autoExclusive: true
                        checked: Theme.id === modelData.id
                        onTriggered: Shell.setLook("theme", modelData.id)
                    }
                    onObjectAdded: (index, object) => themesMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => themesMenu.removeItem(object)
                }
            }
            MenuItem {
                objectName: "lockItem"
                text: qsTr("Lock the bars")
                checkable: true
                checked: Shell.layoutLocked
                onTriggered: Shell.setLayoutLocked(!Shell.layoutLocked)
            }
            MenuItem {
                objectName: "tasksItem"
                text: qsTr("Task manager")
                onTriggered: Shell.openPanel("ushellnt.panel.tasks", controls)
            }
            // Scratchpads: each with its key, ticked while it is shown; a
            // click brings it over the work or puts it away. The first one
            // is made in Settings, Keys & modes.
            Menu {
                id: scratchpadsMenu
                objectName: "scratchpadsItem"
                title: qsTr("Scratchpads")
                popupType: Popup.Window
                readonly property var list: ScratchpadList.list()
                Instantiator {
                    model: scratchpadsMenu.list
                    delegate: MenuItem {
                        required property var modelData
                        objectName: "scratchpad:" + modelData.name
                        text: modelData.key ? qsTr("%1 (%2)").arg(modelData.name).arg(modelData.key) : modelData.name
                        checkable: true
                        checked: modelData.state === "shown"
                        onTriggered: ScratchpadList.toggle(modelData.name)
                    }
                    onObjectAdded: (index, object) => scratchpadsMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => scratchpadsMenu.removeItem(object)
                }
                MenuSeparator {}
                MenuItem {
                    objectName: "addScratchpadItem"
                    text: qsTr("Add a scratchpad…")
                    enabled: ScratchpadList.canAdd() === ""
                    onTriggered: {
                        scratchpadForm.wanted = true // filled before it measures itself
                        scratchpadForm.openFromMenu(controls)
                    }
                }
            }
            // A mode that is on can be ended where people look first. The
            // menu is made anew each time it opens; with no mode the entry
            // is taken out below.
            MenuItem {
                id: endModeItem
                objectName: "endModeItem"
                readonly property bool shown: ["cinema", "game", "presentation"].indexOf(Shell.mode) >= 0
                text: Shell.mode === "cinema" ? qsTr("End cinema mode")
                      : Shell.mode === "game" ? qsTr("End game mode") : qsTr("End presentation mode")
                onTriggered: Shell.setMode("")
            }
            MenuSeparator {}
            MenuItem {
                objectName: "settingsAppItem"
                text: qsTr("µShellNT Settings…")
                onTriggered: Shell.command(["settings"])
            }
            Component.onCompleted: {
                if (scratchpadsMenu.list.length === 0)
                    removeMenu(scratchpadsMenu)
                if (!endModeItem.shown)
                    removeItem(endModeItem)
                // Counted again at once: the menu's window takes its height as
                // it opens, and with the entries just taken out it had an
                // empty strip at its bottom.
                contentItem.forceLayout()
            }
        }
    }

    // The bar's own settings page (its height, icon size, …): each change
    // shows on the bar at once, which stays as it is (no rebuild). Under
    // it, the glass of every bar (GlassSlider). Built on its first opening
    // only (never ahead: few open it).
    Popover {
        id: barSettings
        objectName: "barSettings"
        property bool wanted: false
        onClosed: wanted = false
        prewarmAfter: 0
        content: Component { ColumnLayout {
            id: barPage
            readonly property var win: controls.Window.window
            spacing: 12
            // The few settings people look for first, from the bar and the
            // widgets on it, in one place; the rest of the bar's below.
            SettingsForm {
                id: tweaksForm
                objectName: "tweaks"
                Layout.fillWidth: true
                title: qsTr("Tweaks")
                visible: fields.length > 0
                fields: barSettings.wanted && Shell.layoutRevision >= 0 && barPage.win ? Shell.tweakSettings(barPage.win) : []
                onEdited: (key, value) => Shell.setTweak(barPage.win, key, value)
            }
            // Which screens this bar is on; "Only <monitor>" keeps it on this
            // monitor by its serial and model, wherever it is plugged in.
            RowLayout {
                objectName: "screensRow"
                Layout.fillWidth: true
                visible: barSettings.wanted && Qt.application.screens.length > 1
                readonly property var where: barSettings.wanted && Shell.layoutRevision >= 0 && barPage.win
                                             ? Shell.surfaceScreens(barPage.win) : ({})
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Show this bar on")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                ComboBox {
                    objectName: "screensChoice"
                    implicitWidth: 220
                    enabled: Shell.canEdit
                    textRole: "text"
                    valueRole: "value"
                    model: [
                        { value: "all", text: qsTr("Every screen") },
                        { value: "primary", text: qsTr("The main screen") },
                        { value: "here", text: parent.where.here ? qsTr("Only %1").arg(parent.where.here) : qsTr("Only this monitor") },
                        { value: "others", text: qsTr("Screens without a bar of their own") }
                    ]
                    currentIndex: parent.where.pinnedHere === true ? 2 : Math.max(0, indexOfValue(parent.where.kind || "all"))
                    onActivated: Shell.setSurfaceScreens(barPage.win, currentValue)
                    Accessible.name: qsTr("Show this bar on")
                }
            }
            SettingsForm {
                objectName: "barOwnSettings"
                Layout.fillWidth: true
                title: qsTr("This bar")
                fields: barSettings.wanted && Shell.layoutRevision >= 0 && barPage.win
                        ? Shell.surfaceSettings(barPage.win).filter(f => !f.tweak) : []
                onEdited: (key, value) => Shell.setSurfaceSetting(barPage.win, key, value)
            }
            GlassSlider {
                Layout.fillWidth: true
                window: barSettings.wanted ? barPage.win : null
                visible: barSettings.wanted
            }
        } }
    }

    // A new scratchpad: a name, the app (or a window's title), a key and
    // where it comes from; saved into the layout as one undo step.
    Popover {
        id: scratchpadForm
        objectName: "scratchpadForm"
        property bool wanted: false
        onClosed: wanted = false
        contentItem: Loader {
            active: scratchpadForm.wanted
            sourceComponent: ColumnLayout {
                id: form
                objectName: "scratchpadFormContent"
                spacing: 8
                implicitWidth: 320
                readonly property var apps: Services.get("apps", 1, ["installed"], form)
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

                Text {
                    text: qsTr("New scratchpad")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(15 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                TextField {
                    id: nameField
                    objectName: "scratchpadName"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Name, e.g. terminal")
                }
                ComboBox {
                    id: appBox
                    objectName: "scratchpadApp"
                    Layout.fillWidth: true
                    model: form.apps ? form.apps.installed : null
                    textRole: "name"
                    valueRole: "appId"
                    currentIndex: -1
                    displayText: currentIndex < 0 ? qsTr("Choose an app…") : currentText
                    Accessible.name: qsTr("App")
                    Accessible.description: displayText
                }
                TextField {
                    id: titleField
                    objectName: "scratchpadTitle"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Only a window whose title has… (optional)")
                }
                TextField {
                    id: keyField
                    objectName: "scratchpadKey"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Key, e.g. Ctrl+Alt+T (optional)")
                }
                ComboBox {
                    id: placeBox
                    objectName: "scratchpadPlace"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Where it comes from")
                    Accessible.description: displayText
                    model: [qsTr("From the top"), qsTr("From the bottom"), qsTr("From the left"),
                            qsTr("From the right"), qsTr("In the middle")]
                }
                Text {
                    objectName: "scratchpadSaid"
                    visible: form.said !== ""
                    text: form.said
                    color: Theme.colors.error
                    font.family: Theme.fonts.ui
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Button {
                    objectName: "scratchpadSave"
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("Add")
                    onClicked: {
                        const reason = ScratchpadList.add({
                            name: nameField.text,
                            app: appBox.currentIndex >= 0 ? appBox.currentValue : "",
                            title: titleField.text,
                            key: keyField.text,
                            place: ScratchpadList.places()[placeBox.currentIndex]
                        })
                        form.said = form.why(reason)
                        if (reason === "")
                            scratchpadForm.close()
                    }
                }
            }
        }
    }

    // Shown while editing, beside the bar (above a dock, below a menu bar).
    // A plain window, not a popup: a popup window grabs the mouse, and the
    // bar must stay usable while it is up.
    // Made the first time edit mode starts on this bar (most sessions never
    // edit), then kept: `toolbar` is null until then.
    property Window toolbar: null
    Component {
        id: toolbarComponent
        Window {
            id: toolbarWindow
            objectName: "editToolbar"
            flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.WindowDoesNotAcceptFocus
            color: "transparent"
            // Shown by itself while editing: never the keyboard or the front.
            Component.onCompleted: Shell.neverActivates(toolbarWindow)
            width: card.implicitWidth
            height: card.implicitHeight
            visible: false

            Rectangle {
                id: card
                anchors.fill: parent
                implicitWidth: row.implicitWidth + 12
                implicitHeight: row.implicitHeight + 12
                color: Theme.colors.card
                radius: Theme.metrics.radiusSmall
                border.color: Theme.colors.surfaceBorder
                border.width: Theme.metrics.borderWidth
                Row {
                    id: row
                    anchors.centerIn: parent
                    spacing: 6
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 6
                        rightPadding: 4
                        text: qsTr("Drag widgets, × removes, + adds")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    // Widgets this bar has no room for (in its » menu).
                    Text {
                        objectName: "overflowWarning"
                        visible: controls.overflowing.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        rightPadding: 4
                        width: visible ? Math.min(implicitWidth, 360) : 0
                        elide: Text.ElideRight
                        text: qsTr("%n widget(s) do not fit, in the » menu: %1", "", controls.overflowing.length)
                              .arg(controls.overflowing.join(", "))
                        color: Theme.colors.warning
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    Button {
                        objectName: "undo"
                        text: qsTr("Undo")
                        enabled: Shell.canUndo
                        onClicked: Shell.undo()
                    }
                    Button {
                        objectName: "redo"
                        text: qsTr("Redo")
                        enabled: Shell.canRedo
                        onClicked: Shell.redo()
                    }
                    Button {
                        objectName: "done"
                        text: qsTr("Done")
                        highlighted: true
                        onClicked: Shell.editMode = false
                    }
                }
            }
        }
    }

    // Beside the bar, centred on it, on the side away from its screen edge.
    function place() {
        if (!toolbar)
            return
        const g = controls.mapToGlobal(controls.width / 2, controls.height / 2)
        const screens = Qt.application.screens
        let scr = null
        for (let i = 0; i < screens.length; ++i) {
            const s = screens[i]
            if (g.x >= s.virtualX && g.x < s.virtualX + s.width && g.y >= s.virtualY && g.y < s.virtualY + s.height)
                scr = s
        }
        if (!scr)
            return
        const top = controls.mapToGlobal(0, 0)
        const gap = 10
        const d = { top: g.y - scr.virtualY, bottom: scr.virtualY + scr.height - g.y,
                    left: g.x - scr.virtualX, right: scr.virtualX + scr.width - g.x }
        let edge = "bottom"
        for (const e in d) {
            if (d[e] < d[edge])
                edge = e
        }
        if (edge === "left" || edge === "right") {
            toolbar.x = edge === "left" ? top.x + controls.width + gap : top.x - toolbar.width - gap
            toolbar.y = g.y - toolbar.height / 2
        } else {
            toolbar.x = g.x - toolbar.width / 2
            toolbar.y = edge === "top" ? top.y + controls.height + gap : top.y - toolbar.height - gap
        }
    }

    // The names of the widgets that do not fit on this bar, from its slots
    // (WidgetSlot calls this when its overflow changes).
    property var overflowing: []
    function refreshOverflow() {
        const names = []
        const walk = item => {
            for (const c of item.children) {
                if (c === controls)
                    continue
                if (c.objectName && c.objectName.indexOf("slot:") === 0 && c.overflowNames)
                    names.push(...c.overflowNames)
                walk(c)
            }
        }
        if (controls.parent)
            walk(controls.parent)
        if (JSON.stringify(names) !== JSON.stringify(overflowing))
            overflowing = names
    }
    // A warning that comes or goes makes the toolbar wider or narrower.
    onOverflowingChanged: {
        if (toolbar && toolbar.visible)
            Qt.callLater(place)
    }

    // A slot of this bar with a card open (WidgetSlot.cardUp).
    function cardUp() {
        const walk = item => {
            for (const c of item.children) {
                if (c !== controls && (c.cardUp === true || walk(c)))
                    return true
            }
            return false
        }
        return controls.parent ? walk(controls.parent) : false
    }

    // Away while a card is open at the bar: both stand in the same place,
    // and the toolbar came over the card's last rows (WidgetSlot calls this).
    function sync() {
        if (toolbar && Shell.editMode && controls.cardUp()) {
            toolbar.visible = false
        } else if (Shell.editMode && controls.width > 0) {
            if (!toolbar)
                toolbar = toolbarComponent.createObject(controls)
            if (!toolbar)
                return
            place()
            toolbar.visible = true
        } else if (!Shell.editMode && toolbar) {
            toolbar.visible = false
        }
    }
    Connections {
        target: Shell
        function onEditChanged() {
            controls.refreshOverflow()
            controls.sync()
        }
    }
    onWidthChanged: if (Shell.editMode) Qt.callLater(sync)
    Component.onCompleted: {
        if (Shell.editMode)
            Qt.callLater(sync)
        Qt.callLater(refreshOverflow)
    }
}
