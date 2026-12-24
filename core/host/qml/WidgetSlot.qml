// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import UShellNT
import UShellNT.Theme

// A place in a surface where the user's widgets go. The surface plugin puts
// WidgetSlot { name: "end" } where it wants them; the layout says which
// widgets are in "end". A widget that fails to load becomes an error tile in
// its place - it never takes the surface down.
//
// Widgets get `settings` (their instance's settings, defaults filled in),
// `vertical` (true on a left or right edge), `compact` (a slim bar such as
// the menu bar: one line, small icons) and `screen` (the id providers use
// for this screen, e.g. windows/1 "screen") if they declare them. The bar's
// own settings reach them, followed live, as `edge`, `barIconSize` (icons
// in pixels, 0: the widget's own size) and `magnify` (how much icons grow
// under the pointer, 1: not at all; the dock's).
//
// A widget with nothing to show (no VPN, nothing playing) takes no room. One
// the user added stays all the same (the layout's `showEmpty`, set by
// Shell.addWidget): its dimmed sign, whose tip says what it waits for - the
// manifest's widget.glyph and widget.waits. In edit mode every empty widget
// has such a place, with its name, so it can be moved and removed.
//
// Edit mode (Shell.editMode): every widget is a tile - drag it along the
// bar to move it, x removes it, a right click moves it to another slot or
// bar - and a + at the end of the slot adds one. The widgets themselves get
// no clicks meanwhile.
//
// Right click (WidgetMenu): a widget without a menu of its own gets the
// slot's - what it offers itself (`function menuActions(p)`: a list of
// { text, run, enabled }; p is where the click was, null from the keyboard),
// then Widget settings…, Edit bars and Remove from the bar. One that has its
// own says so with keyboardMenu() or `handlesTouchHold: true`; it declares
// `property var addBarEntries: null`, which the slot fills in, and calls it
// with its menu to get the same three at its end. (The disks hold per part, yet give menuActions(): theirs is
// the slot's.)
//
// Touch (docs/touch.md): a finger held on a widget is its right click - the
// widget's own menu when it has one (keyboardMenu), else what its tooltip
// says (`tip`: a finger has no hover), and held again while that shows, the
// slot's menu for it; held on an edit-mode tile, the tile's menu. A widget that
// holds per part (the apps' buttons, the tray's icons) declares
// `handlesTouchHold: true` and the slot leaves its holds alone.
//
// Overflow: a bar gives each slot its room along the edge (maxLength). What
// does not fit is never cut off, past the edge or under another slot: it
// leaves the bar for a » menu, where the same widgets work as usual. They
// go from the slot's inner end, the one facing the bar's middle ("start"
// loses its last widgets first, "end" its first, "center" its last), so
// what sits at the screen's corners stays longest; the clock and the tray
// go last of all. The » takes their place at that inner end. Edit mode's
// toolbar names what does not fit. In edit mode the empty widgets first give
// up their names (`terse`), which they have on the bar only then.
//
// Text glow (Gloss over a busy backdrop): the bar sets `halo` and
// `haloStrength` from its GlassSurface (halo, textGlow) and the slot puts a
// soft halo behind what it shows (TextHalo, as a layer) - but never on a
// slot holding app icons (the apps widget, the tray): icons are left as
// their apps drew them, with nothing around them. Nor while icons grow under
// the pointer, which a layer would cut.
Grid {
    id: slot
    objectName: "slot:" + name

    property string name
    property bool vertical: false
    property bool compact: false
    // Set by the bar from its settings (see above).
    property string edge
    property int iconSize: 0
    property real magnify: 1
    // The wave of icons growing under the pointer (IconWave): where the
    // pointer is along this slot, how much of the wave there is now (0 .. 1),
    // and how far the bar moves this slot for what grows beside it. What
    // grows in here pushes its neighbours by waveBefore and waveAfter.
    property real wavePoint: 0
    property real waveAmount: 0
    property real waveShift: 0
    readonly property var wave: {
        const before = [], after = []
        if (waveAmount > 0) {
            for (let i = 0; i < widgets.count; ++i) {
                const tile = widgets.itemAt(i)
                before.push(tile && tile.visible ? tile.waveBefore : 0)
                after.push(tile && tile.visible ? tile.waveAfter : 0)
            }
        }
        const sum = list => list.reduce((a, b) => a + b, 0)
        return { before: sum(before), after: sum(after),
                 shift: before.map((b, i) => sum(after.slice(0, i)) - sum(before.slice(i + 1))) }
    }
    readonly property real waveBefore: wave.before
    readonly property real waveAfter: wave.after
    // A widget asks for none now (one of its icons is being dragged).
    property bool waveHeld: false
    function readHeld() {
        let held = false
        for (let i = 0; i < widgets.count; ++i) {
            const tile = widgets.itemAt(i)
            held = held || (tile !== null && tile.waveHold)
        }
        waveHeld = held
    }
    transform: Translate {
        x: slot.vertical ? 0 : slot.waveShift
        y: slot.vertical ? slot.waveShift : 0
    }
    // The bar's text glow (see above): wanted, and how strong (0 .. 1).
    property bool halo: false
    property real haloStrength: 0
    // Widgets that show other apps' icons: no halo over them.
    readonly property var appIconWidgets: ["ushellnt.widget.apps", "ushellnt.widget.tray"]
    readonly property bool holdsAppIcons: items.some(w => appIconWidgets.indexOf(w.plugin) >= 0)
    layer.enabled: halo && haloStrength > 0 && magnify <= 1 && !holdsAppIcons
    layer.effect: TextHalo { strength: slot.haloStrength }

    // The room the bar gives this slot along its edge, in pixels; -1: no limit.
    property real maxLength: -1
    // Instance ids of the widgets that did not fit: hidden here, in the » menu.
    property var hidden: []
    readonly property int overflowCount: hidden.length
    // (Never one whose plugin is turned off: it shows nowhere.)
    readonly property var overflowItems: items.filter(w => hidden.indexOf(w.instanceId) >= 0
                                                      && !(Shell.pluginsRevision >= 0 && Shell.pluginOff(w.plugin)))
    readonly property var overflowNames: overflowItems.map(w => w.name || w.plugin)
    // Edit mode, short of room: the empty widgets are their signs alone.
    property bool terse: false
    // Every widget at its full size, for a bar that shares its room out.
    property real naturalLength: 0
    // What the slot takes now, » included.
    readonly property real usedLength: vertical ? implicitHeight : implicitWidth
    readonly property int moreSize: compact ? 22 : 28
    // The widgets kept to the last: the clock and the tray.
    readonly property var lastToGo: ["ushellnt.widget.clock", "ushellnt.widget.tray"]

    // Keyboard in the bar (Shell.takeKeys: Win+T, Win+B): Tab goes from
    // widget to widget. A widget with its own keyboard (keyboardEnter(), the
    // apps and the tray) takes it itself; any other gets a ring on its tile,
    // Enter or Space runs its keyboardActivate(tile) if it has one, Shift+F10
    // or the menu key its keyboardMenu(tile) - both get the tile, to give the
    // keyboard back to when their popover or menu closes; without one, the
    // slot's menu for it (WidgetMenu), or the bar's own, opens at the tile -
    // and Esc gives the keyboard back to the window that had it.
    readonly property bool keyNavigating: Shell.keyboardBar !== null && Shell.keyboardBar === slot.Window.window

    // The bar's settings a widget declares, bound so they change with the
    // bar; in the » menu nothing grows under the pointer. `tile`: the
    // widget's place on the bar, for the pointer in its own coordinates.
    function follow(item, onBar, tile) {
        const bound = { edge: () => slot.edge, barIconSize: () => slot.iconSize,
                        magnify: () => onBar ? slot.magnify : 1,
                        wavePoint: () => tile ? slot.wavePoint - (slot.vertical ? tile.y : tile.x) : 0,
                        waveAmount: () => onBar ? slot.waveAmount : 0 }
        for (const key in bound) {
            if (key in item)
                item[key] = Qt.binding(bound[key])
        }
    }

    // Which widgets fit: all of them, or the most that fit with the » beside.
    function relayout() {
        // Between a new list and its tiles the two can differ for a moment.
        const n = Math.min(widgets.count, items.length)
        const len = [], names = []
        for (let i = 0; i < n; ++i) {
            const t = widgets.itemAt(i)
            names.push(t ? t.nameLength : 0)
            // With its name, also while the names are given up.
            len.push(t ? (vertical ? t.implicitHeight : t.implicitWidth + (terse ? t.nameLength : 0)) : 0)
        }
        // A positioner leaves out what has no size, and its spacing with it.
        const sum = shown => {
            let total = 0, count = 0
            for (const i of shown) {
                if (len[i] > 0) {
                    total += len[i]
                    ++count
                }
            }
            return total + Math.max(0, count - 1) * spacing
        }
        const all = [...Array(n).keys()]
        const extra = add.visible ? add.width + spacing : 0
        naturalLength = sum(all) + extra
        let out = []
        const tight = maxLength >= 0 && naturalLength > maxLength
        const giveUp = tight && names.some(l => l > 0)
        if (giveUp)
            names.forEach((l, i) => len[i] -= l)
        terse = giveUp
        if (tight && sum(all) + extra > maxLength) {
            // What takes no room (a widget whose plugin is turned off) has
            // nothing to move to the » menu.
            let order = (name === "end" ? all.slice() : all.slice().reverse()).filter(i => len[i] > 0)
            const last = i => lastToGo.indexOf(items[i].plugin) >= 0
            order = order.filter(i => !last(i)).concat(order.filter(i => last(i)))
            const shown = all.slice()
            for (const i of order) {
                if (sum(shown) + spacing + moreSize + extra <= maxLength)
                    break
                shown.splice(shown.indexOf(i), 1)
                out.push(items[i].instanceId)
            }
            out = items.map(w => w.instanceId).filter(id => out.indexOf(id) >= 0)
        }
        if (JSON.stringify(out) !== JSON.stringify(hidden))
            hidden = out
    }
    onMaxLengthChanged: Qt.callLater(relayout)
    onItemsChanged: Qt.callLater(relayout)
    onSpacingChanged: Qt.callLater(relayout)
    onEditingChanged: Qt.callLater(relayout)

    // Edit mode's toolbar (EditControls, in the same window) lists what
    // does not fit on its bar.
    onOverflowNamesChanged: tellEditControls("refreshOverflow")
    // The list of widgets or a widget's settings open over this slot: the
    // toolbar would lie over the card's last rows and take their clicks.
    readonly property bool cardUp: catalogue.visible || widgetSettings.visible
    onCardUpChanged: tellEditControls("sync")
    function tellEditControls(what) {
        const w = slot.Window.window
        if (!w)
            return
        for (const c of w.contentItem.children) {
            if (c.objectName === "editControls" && c[what])
                c[what]()
        }
    }

    readonly property bool editing: Shell.editMode
    readonly property int surfaceIndex: slot.Window.window ? Shell.surfaceIndex(slot.Window.window) : -1

    flow: vertical ? Grid.TopToBottom : Grid.LeftToRight
    columns: vertical ? 1 : -1
    rows: vertical ? -1 : 1
    spacing: editing ? Math.max(Theme.metrics.spacing, 6) : Theme.metrics.spacing
    verticalItemAlignment: Grid.AlignVCenter
    horizontalItemAlignment: Grid.AlignHCenter

    // The place of tile `index` among those on the bar (what dropIndex()
    // counts): tiles of plugins turned off, or in the » menu, are not there.
    function shownIndex(index) {
        let shown = 0
        for (let i = 0; i < index && i < widgets.count; ++i) {
            const item = widgets.itemAt(i)
            if (item && item.visible)
                ++shown
        }
        return shown
    }
    // Where a tile dragged to `pos` (along the slot, in its coordinates) lands.
    // A finger held on a widget's tile (see "Touch" above).
    function touchHeld(tile, widget, p) {
        if (widget && typeof widget.keyboardMenu === "function") {
            touchTip.close()
            widget.keyboardMenu(null)
            return
        }
        const tip = widget && typeof widget.tip === "string" ? widget.tip : ""
        if (tip !== "" && !(touchTip.opened && touchTip.parent === tile)) {
            touchTip.close()
            touchTip.parent = tile
            touchTip.text = tip
            touchTip.open()
            return
        }
        touchTip.close()
        if (tile.plainMenu)
            tile.openWidgetMenu(p, null)
        else
            Shell.openBarMenu(tile, p.x, p.y)
    }
    // Something to set for the widget, or keys to keep.
    function canSet(data) {
        return !data.error && (Shell.widgetSettings(data.instanceId).length > 0
                               || Secrets.keepersFor(data.plugin).length > 0)
    }
    function openSettingsOf(tile) {
        widgetSettings.openFor(tile, tile.modelData.instanceId, tile.modelData.name || tile.modelData.plugin,
                               tile.modelData.plugin)
    }
    // Removed with a right click, not in edit mode with its toolbar: a card
    // that undoes it. (Here and with the words made first: the tile, and what
    // called this, are gone once the widget is.)
    function removeFromBar(data) {
        const words = qsTr("Removed: %1").arg(data.name || data.plugin)
        const undo = qsTr("Undo")
        if (Shell.removeWidget(data.instanceId))
            Shell.offerUndo(words, undo)
    }
    // What every widget's menu ends with (see "Right click" above).
    function addBarEntries(menu, tile) {
        const data = tile.modelData
        const line = () => menu.addItem(menuLine.createObject(menu.contentItem))
        const entry = (name, text, enabled, run) => {
            const item = menuEntry.createObject(menu.contentItem, { objectName: name, text: text, enabled: enabled })
            item.triggered.connect(run)
            menu.addItem(item)
            return item
        }
        if (menu.count > 0)
            line()
        const settings = entry("widgetSettingsItem", qsTr("Widget settings…"), false, () => slot.openSettingsOf(tile))
        // Asked a moment later: a plugin's own menu calls this, and what is
        // to be set is not told to code of a plugin's (Caller).
        Qt.callLater(() => { if (settings) settings.enabled = Shell.canEdit && slot.canSet(data) })
        entry("widgetEditItem", qsTr("Edit bars"), Shell.canEdit, () => Shell.editMode = true)
        line()
        entry("widgetRemoveItem", qsTr("Remove from the bar"), Shell.canEdit, () => slot.removeFromBar(data))
        menu.contentItem.forceLayout() // as the bar's menu: its window takes this height
    }
    Component { id: menuLine; MenuSeparator {} }
    Component { id: menuEntry; MenuItem {} }

    // The tooltip a finger asked for: gone after a while or at the next
    // press anywhere else.
    BarTip {
        id: touchTip
        objectName: "touchTip"
        delay: 0
        timeout: 4000
    }

    function dropIndex(from, pos) {
        let to = 0
        for (let i = 0; i < widgets.count; ++i) {
            const item = widgets.itemAt(i)
            if (i === from || !item || !item.visible) // not on the bar: in the » menu
                continue
            const centre = vertical ? item.y + item.height / 2 : item.x + item.width / 2
            if (centre < pos)
                ++to
        }
        return to
    }

    // The slot's widgets; read again after an edit, and swapped only when
    // this slot changed (a new list rebuilds every widget in it).
    property var items: []
    function readItems() {
        const next = slot.Window.window ? Shell.widgetsFor(slot.Window.window, slot.name) : []
        if (JSON.stringify(next) !== JSON.stringify(items))
            items = next
    }
    Connections {
        target: Shell
        function onLayoutChanged() { slot.readItems() }
    }
    Window.onWindowChanged: readItems()
    Component.onCompleted: readItems()

    // The » where widgets left the bar; before them in "end", after them elsewhere.
    MoreButton { inner: slot.name === "end"; owner: slot; popup: overflowMenu }

    Repeater {
        id: widgets
        model: slot.items
        onItemAdded: Qt.callLater(slot.relayout)
        onItemRemoved: Qt.callLater(slot.relayout)

        delegate: Item {
            id: tile
            required property var modelData
            required property int index
            objectName: "tile:" + modelData.instanceId
            // Its plugin turned off in the plugin index (or by the
            // administrator): the tile holds nothing and takes no room - the
            // layout keeps its place, and the widget loads there again when
            // the plugin is turned on, without a restart. Its popovers and
            // cards were the widget's own and close with it.
            readonly property bool off: Shell.pluginsRevision >= 0 && Shell.pluginOff(modelData.plugin)
            onOffChanged: off ? loader.unload() : loader.reload()
            // Off the bar when it does not fit: then in the » menu.
            visible: !off && slot.hidden.indexOf(modelData.instanceId) < 0

            implicitWidth: placeholder ? emptyPlace.implicitWidth : loader.implicitWidth
            implicitHeight: placeholder ? emptyPlace.implicitHeight : loader.implicitHeight
            width: implicitWidth
            height: implicitHeight
            onImplicitWidthChanged: Qt.callLater(slot.relayout)
            onImplicitHeightChanged: Qt.callLater(slot.relayout)
            z: drag.active ? 10 : 0
            // Nothing to show now: see "A widget with nothing to show". Just
            // loaded, a widget is empty until its services answer: not said yet.
            readonly property bool blank: !off && loader.item !== null && loader.sourceComponent !== errorTile
                                          && (loader.implicitWidth <= 0 || loader.implicitHeight <= 0)
            property bool fresh: true
            Timer {
                interval: 1500
                running: tile.fresh
                onTriggered: tile.fresh = false
            }
            readonly property bool placeholder: blank && !Shell.kiosk
                                                && (slot.editing || (modelData.showEmpty === true && !fresh))
            // What its name takes in edit mode, shown or given up.
            readonly property real nameLength: emptyPlace.item ? emptyPlace.item.nameLength : 0
            onNameLengthChanged: Qt.callLater(slot.relayout)
            readonly property string waitsFor: slot.waitWords(modelData.name || modelData.plugin, modelData.waits)
            property bool emptyMenuUp: false
            function openEmptyMenu(keyboard) {
                const menu = emptyMenu.createObject(tile)
                emptyMenuUp = true
                if (keyboard)
                    menu.popup(tile, 0, slot.vertical ? 0 : tile.height)
                else
                    menu.popup()
            }

            // Its right click is the slot's menu (see "Right click" above).
            readonly property bool plainMenu: {
                const w = loader.item
                if (!w || placeholder || slot.editing || Shell.kiosk || loader.sourceComponent === errorTile)
                    return false
                return typeof w.keyboardMenu !== "function"
                       && (typeof w.menuActions === "function" || w.handlesTouchHold !== true)
            }
            // At `at` (the tile's coordinates), or beside the tile from the
            // keyboard (`back`: the item that has it again afterwards).
            function openWidgetMenu(at, back) {
                const w = loader.item
                const p = back ? null : w.mapFromItem(tile, at.x, at.y)
                const offered = typeof w.menuActions === "function" ? w.menuActions(p) : []
                const menu = widgetMenu.createObject(tile, {
                    actions: Array.from(offered || []).filter(a => a && a.text && typeof a.run === "function")
                })
                slot.addBarEntries(menu, tile)
                if (back) {
                    menu.closed.connect(() => { if (back.visible) back.forceActiveFocus(Qt.PopupFocusReason) })
                    menu.showBeside(tile, slot.vertical)
                } else {
                    menu.popup(tile, at.x, at.y)
                }
            }
            TapHandler {
                objectName: "widgetRightClick"
                acceptedButtons: Qt.RightButton
                acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
                enabled: tile.plainMenu
                onTapped: point => tile.openWidgetMenu(point.position, null)
            }
            Component {
                id: widgetMenu
                WidgetMenu {}
            }

            // What grows in this widget pushes the others, and they it.
            readonly property real waveBefore: loader.item && loader.item.waveBefore > 0 ? loader.item.waveBefore : 0
            readonly property real waveAfter: loader.item && loader.item.waveAfter > 0 ? loader.item.waveAfter : 0
            readonly property real waveShift: slot.wave.shift[index] || 0
            readonly property bool waveHold: loader.item !== null && loader.item.waveHold === true
            onWaveHoldChanged: slot.readHeld()
            Component.onDestruction: Qt.callLater(slot.readHeld)
            transform: [
                Translate { id: shift },
                Translate {
                    x: slot.vertical ? 0 : tile.waveShift
                    y: slot.vertical ? tile.waveShift : 0
                }
            ]

            readonly property bool ownKeyboard: loader.item !== null && typeof loader.item.keyboardEnter === "function"
            activeFocusOnTab: slot.keyNavigating && visible && !slot.editing && !ownKeyboard
            Accessible.role: Accessible.Grouping
            // A widget that shows nothing is not there for Narrator either:
            // Qt tells an item without a size as big as the slot round it,
            // and an empty battery lay over the tray, the volume and all.
            Accessible.ignored: blank && !placeholder
            Accessible.name: tile.modelData.name || tile.modelData.plugin
            // What the widget shows, said by Narrator on the tile: its own
            // accessibleDescription, else its tooltip text (`tip`) - the
            // battery's "Battery 54%: charging", not only "Battery".
            Accessible.description: {
                const w = loader.item
                if (!w)
                    return ""
                if (tile.placeholder)
                    return tile.waitsFor
                if (typeof w.accessibleDescription === "string")
                    return w.accessibleDescription
                return typeof w.tip === "string" ? w.tip : ""
            }
            // Narrator's "press" on the tile: what Enter does.
            Accessible.onPressAction: {
                if (loader.item && typeof loader.item.keyboardActivate === "function")
                    loader.item.keyboardActivate(tile)
            }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Escape) {
                    Shell.giveKeysBack(true)
                    event.accepted = true
                } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space)
                           && loader.item && typeof loader.item.keyboardActivate === "function") {
                    loader.item.keyboardActivate(tile)
                    event.accepted = true
                } else if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                    // The widget's own menu, or the slot's for it; else the
                    // bar's, at the tile on the bar's inner side.
                    if (tile.placeholder)
                        tile.openEmptyMenu(true)
                    else if (loader.item && typeof loader.item.keyboardMenu === "function")
                        loader.item.keyboardMenu(tile)
                    else if (tile.plainMenu)
                        tile.openWidgetMenu(null, tile)
                    else
                        Shell.openBarMenu(tile, slot.vertical ? tile.width : tile.width / 2,
                                          slot.vertical ? tile.height / 2 : 0, true)
                    event.accepted = true
                }
            }
            Rectangle {
                objectName: "tileFocusRing:" + tile.modelData.instanceId
                visible: tile.activeFocus
                anchors.fill: parent
                anchors.margins: -2
                radius: Theme.metrics.radiusSmall
                color: "transparent"
                border.width: Theme.metrics.focusWidth || 2
                border.color: Theme.colors.focus || Theme.colors.accent
                z: 30
            }
            // A finger held on the widget (see "Touch" above).
            TouchHold {
                objectName: "tileHold:" + tile.modelData.instanceId
                enabled: !slot.editing && loader.item !== null && loader.item.handlesTouchHold !== true
                onHeld: p => slot.touchHeld(tile, loader.item, p)
            }

            // The place of an empty widget.
            Loader {
                id: emptyPlace
                active: tile.placeholder
                anchors.centerIn: parent
                sourceComponent: Item {
                    id: place
                    objectName: "empty:" + tile.modelData.instanceId
                    readonly property int signLength: slot.compact ? 28 : 32
                    readonly property real nameLength: slot.editing && !slot.vertical
                                                       ? 28 + emptyName.implicitWidth + 8 - signLength : 0
                    readonly property bool named: nameLength > 0 && !slot.terse
                    implicitWidth: signLength + (named ? nameLength : 0)
                    implicitHeight: slot.compact ? 24 : 32
                    WidgetGlyph {
                        x: place.named ? 6 : (place.width - width) / 2
                        anchors.verticalCenter: parent.verticalCenter
                        path: tile.modelData.glyph || ""
                        size: slot.compact ? 16 : 20
                        // Dimmed, yet seen on light glass; as clear as text in high contrast.
                        opacity: Theme.highContrast ? 1 : 0.55
                    }
                    Text {
                        id: emptyName
                        visible: place.named
                        x: 28
                        anchors.verticalCenter: parent.verticalCenter
                        text: tile.modelData.name || tile.modelData.plugin
                        color: Theme.colors.text
                        opacity: Theme.highContrast ? 1 : 0.75
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.barTextScale)
                    }
                    HoverHandler { id: placeHover }
                    BarTip {
                        objectName: "emptyTip"
                        visible: placeHover.hovered && !slot.editing && !tile.emptyMenuUp
                        text: tile.waitsFor
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !slot.editing
                        acceptedButtons: Qt.RightButton
                        onClicked: tile.openEmptyMenu(false)
                    }
                }
            }
            // An empty widget's right click: gone while it is empty, or for good.
            Component {
                id: emptyMenu
                Menu {
                    objectName: "emptyMenu"
                    popupType: Popup.Window
                    onClosed: {
                        tile.emptyMenuUp = false
                        destroy(1000)
                    }
                    MenuItem { text: tile.modelData.name || tile.modelData.plugin; enabled: false }
                    MenuSeparator {}
                    MenuItem {
                        objectName: "hideEmptyItem"
                        text: qsTr("Hide when empty")
                        enabled: Shell.canEdit
                        onTriggered: Shell.setWidgetShowEmpty(tile.modelData.instanceId, false)
                    }
                    MenuItem {
                        text: qsTr("Remove from the bar")
                        enabled: Shell.canEdit
                        onTriggered: slot.removeFromBar(tile.modelData)
                    }
                }
            }

            Loader {
                id: loader
                width: implicitWidth
                height: implicitHeight
                enabled: !slot.editing

                Component.onCompleted: {
                    if (!tile.off)
                        loader.reload()
                }
                // What the tile shows when its plugin is on: the widget, or
                // the error tile the bar's list asks for.
                function reload() {
                    if (tile.modelData.error) {
                        sourceComponent = errorTile
                        return
                    }
                    loader.load()
                }
                // Its plugin turned off: the widget goes (and with it what
                // it opened), and the Loader lets go of its component too,
                // so the engine may drop the compiled file (Host trims its
                // cache) and a turn on reads the plugin's files anew.
                function unload() {
                    loader.stoppedReason = ""
                    loader.loadError = ""
                    loader.sourceComponent = undefined
                    loader.source = ""
                }
                // Shell.loading()/loaded() around the load: the guard names
                // the plugin should it crash the shell, and an exception it
                // throws while starting stops it (core/host/host.cpp).
                function load() {
                    Shell.loading(tile.modelData.plugin)
                    setSource(tile.modelData.url)
                    Shell.loaded(tile.modelData.plugin)
                }
                // What the slot tells a widget, set only where the widget declares
                // the property (initial properties would fail on the others).
                onLoaded: {
                    const given = { settings: tile.modelData.settings, vertical: slot.vertical, compact: slot.compact,
                                    screen: tile.modelData.screen }
                    for (const key in given) {
                        if (key in item)
                            item[key] = given[key]
                    }
                    if ("addBarEntries" in item)
                        item.addBarEntries = menu => slot.addBarEntries(menu, tile)
                    slot.follow(item, true, tile)
                }
                onStatusChanged: {
                    if (status === Loader.Error) {
                        // The engine's own words, in the log and on the tile
                        // (VM run 13 said only "failed to load"): the
                        // compiled component is cached, asking again is cheap.
                        const component = Qt.createComponent(tile.modelData.url)
                        loadError = component.status === Component.Error ? component.errorString().trim() : ""
                        console.warn("widget", tile.modelData.plugin, "failed to load:", loadError)
                        sourceComponent = errorTile
                    }
                }
                property string loadError

                // Its script was stopped (it ran too long and froze the
                // shell): an error tile now, or it would freeze it again on
                // its next timer. Back after a restart or a layout change.
                property string stoppedReason
                Connections {
                    target: Shell
                    function onWidgetStopped(plugin, reason) {
                        if (plugin !== tile.modelData.plugin || loader.sourceComponent === errorTile || tile.off)
                            return
                        console.warn("widget", plugin, "stopped:", reason)
                        loader.stoppedReason = reason
                        loader.sourceComponent = errorTile
                    }
                    // "Try again" on one of its tiles: every tile of it
                    // stopped this session loads it again.
                    function onWidgetRetried(plugin) {
                        if (plugin !== tile.modelData.plugin || !loader.stoppedReason || tile.modelData.error || tile.off)
                            return
                        loader.stoppedReason = ""
                        loader.sourceComponent = undefined
                        loader.load()
                    }
                }

                Component {
                    id: errorTile
                    ErrorTile {
                        title: tile.modelData.name || tile.modelData.plugin
                        reason: tile.modelData.error || loader.stoppedReason || loader.loadError.split("\n")[0]
                                || qsTr("This widget stopped")
                        plugin: tile.modelData.plugin
                        // Stopped (not missing or broken): it may be tried again.
                        canRetry: !!tile.modelData.retry || !!loader.stoppedReason
                    }
                }
            }

            // Edit mode: the tile over the widget.
            Item {
                id: editTile
                objectName: "edit:" + tile.modelData.instanceId
                visible: slot.editing
                anchors.fill: parent
                anchors.margins: -3

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.metrics.radiusSmall
                    color: Qt.rgba(Theme.colors.accent.r, Theme.colors.accent.g, Theme.colors.accent.b,
                                   drag.active ? 0.3 : tileHover.hovered ? 0.2 : 0.1)
                    border.width: tile.placeholder ? 0 : 1.5
                    border.color: Theme.colors.accent
                }
                // Dashed round a widget that has nothing to show now.
                Shape {
                    visible: tile.placeholder
                    anchors.fill: parent
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeColor: Theme.colors.accent
                        strokeWidth: 1.5
                        fillColor: "transparent"
                        strokeStyle: ShapePath.DashLine
                        dashPattern: [3, 2]
                        PathRectangle {
                            x: 0.75
                            y: 0.75
                            width: Math.max(0, editTile.width - 1.5)
                            height: Math.max(0, editTile.height - 1.5)
                            radius: Math.min(Theme.metrics.radiusSmall, editTile.height / 2)
                        }
                    }
                }
                HoverHandler { id: tileHover }
                // An empty widget without its name (no room, or a bar along
                // a side): the name is here.
                BarTip {
                    objectName: "namelessTip"
                    visible: tileHover.hovered && tile.placeholder && (slot.terse || slot.vertical) && !drag.active
                    text: tile.modelData.name || tile.modelData.plugin
                }
                // Catches every click, so the widget gets none.
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onClicked: tileMenu.createObject(tile).popup()
                }
                // A finger held on the tile: the same menu, where it is.
                TouchHold {
                    objectName: "editHold:" + tile.modelData.instanceId
                    onHeld: p => tileMenu.createObject(tile).popup(editTile, p.x, p.y)
                }
                DragHandler {
                    id: drag
                    target: null
                    // Taken away (Esc, another grab, edit mode left under
                    // the finger): the tile goes back, nothing is moved.
                    property bool cancelled: false
                    onCanceled: cancelled = true
                    xAxis.enabled: !slot.vertical
                    yAxis.enabled: slot.vertical
                    onActiveTranslationChanged: {
                        shift.x = slot.vertical ? 0 : activeTranslation.x
                        shift.y = slot.vertical ? activeTranslation.y : 0
                    }
                    onActiveChanged: {
                        if (active) {
                            cancelled = false
                            return
                        }
                        const pos = slot.vertical ? tile.y + shift.y + tile.height / 2 : tile.x + shift.x + tile.width / 2
                        shift.x = 0
                        shift.y = 0
                        if (cancelled || !Shell.editMode)
                            return
                        const to = slot.dropIndex(tile.index, pos)
                        if (to !== slot.shownIndex(tile.index))
                            Shell.moveWidget(tile.modelData.instanceId, slot.surfaceIndex, slot.name, to, slot.Window.window)
                    }
                }
                // x: remove.
                Rectangle {
                    objectName: "remove"
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: -5
                    width: 16
                    height: 16
                    radius: 8
                    color: removeHover.hovered ? Theme.colors.error : Theme.colors.card
                    border.color: Theme.colors.surfaceBorder
                    Text {
                        anchors.centerIn: parent
                        text: "✕"
                        font.pixelSize: 9
                        color: removeHover.hovered ? "white" : Theme.colors.text
                    }
                    HoverHandler { id: removeHover }
                    TapHandler { onTapped: Shell.removeWidget(tile.modelData.instanceId) }
                }
            }

            // Right click in edit mode: move to another slot or bar, remove.
            Component {
                id: tileMenu
                Menu {
                    id: menu
                    popupType: Popup.Window
                    onClosed: destroy(1000)
                    MenuItem { text: tile.modelData.name || tile.modelData.plugin; enabled: false }
                    MenuSeparator {}
                    Menu {
                        id: moveMenu
                        title: qsTr("Move to")
                        popupType: Popup.Window
                        // One submenu per bar of the layout, with its three slots.
                        Instantiator {
                            model: Shell.surfaceList()
                            delegate: Menu {
                                id: surfaceMenu
                                required property var modelData
                                title: modelData.name + " (" + modelData.edge
                                       + (modelData.monitor ? ", " + modelData.monitor : "") + ")"
                                popupType: Popup.Window
                                MenuItem {
                                    text: qsTr("Start")
                                    onTriggered: Shell.moveWidget(tile.modelData.instanceId, surfaceMenu.modelData.index, "start", -1)
                                }
                                MenuItem {
                                    text: qsTr("Middle")
                                    onTriggered: Shell.moveWidget(tile.modelData.instanceId, surfaceMenu.modelData.index, "center", -1)
                                }
                                MenuItem {
                                    text: qsTr("End")
                                    onTriggered: Shell.moveWidget(tile.modelData.instanceId, surfaceMenu.modelData.index, "end", -1)
                                }
                            }
                            onObjectAdded: (index, object) => moveMenu.insertMenu(index, object)
                            onObjectRemoved: (index, object) => moveMenu.removeMenu(object)
                        }
                    }
                    // Which of the bar's screens it shows on: by default
                    // every one (the tray and the clock on each screen).
                    // Offered with several screens, or while kept to some.
                    Menu {
                        id: screensOfWidget
                        objectName: "widgetScreensMenu"
                        title: qsTr("Show on")
                        popupType: Popup.Window
                        readonly property string where: Shell.layoutRevision >= 0
                                                        ? Shell.widgetScreens(tile.modelData.instanceId) : ""
                        enabled: Qt.application.screens.length > 1 || (where !== "all" && where !== "")
                        MenuItem {
                            objectName: "widgetScreensAll"
                            text: qsTr("Every screen")
                            checkable: true
                            // One of them is always on: a click on it does not take the tick away.
                            autoExclusive: true
                            checked: screensOfWidget.where === "all"
                            onTriggered: Shell.setWidgetScreens(tile.modelData.instanceId, "all")
                        }
                        MenuItem {
                            objectName: "widgetScreensPrimary"
                            text: qsTr("The main screen only")
                            checkable: true
                            autoExclusive: true
                            checked: screensOfWidget.where === "primary"
                            onTriggered: Shell.setWidgetScreens(tile.modelData.instanceId, "primary")
                        }
                        MenuItem {
                            objectName: "widgetScreensOthers"
                            text: qsTr("Every screen but the main one")
                            checkable: true
                            autoExclusive: true
                            checked: screensOfWidget.where === "others"
                            onTriggered: Shell.setWidgetScreens(tile.modelData.instanceId, "others")
                        }
                    }
                    MenuItem {
                        objectName: "showEmptyItem"
                        text: qsTr("Hide when empty")
                        checkable: true
                        checked: tile.modelData.showEmpty !== true
                        enabled: !tile.modelData.error
                        onTriggered: Shell.setWidgetShowEmpty(tile.modelData.instanceId, tile.modelData.showEmpty !== true)
                    }
                    MenuItem {
                        objectName: "settingsItem"
                        text: qsTr("Settings…")
                        // Grey for a widget with nothing to set and no keys to keep.
                        enabled: slot.canSet(tile.modelData)
                        onTriggered: slot.openSettingsOf(tile)
                    }
                    MenuItem {
                        text: qsTr("Remove")
                        onTriggered: Shell.removeWidget(tile.modelData.instanceId)
                    }
                }
            }
        }
    }

    // A widget's settings page ("Settings…" in its menu, in edit mode or not). On the
    // slot, not on the tile: a change gives the slot new tiles, the card
    // stays open over them and shows the widget as it now is.
    Popover {
        id: widgetSettings
        objectName: "widgetSettings"
        property string instanceId
        property string name
        property string plugin
        // API keys and tokens for it, kept in the secrets store, not in the
        // layout: the widget's own and its providers' ([{ id, name }]).
        property var keepers: []
        onClosed: {
            instanceId = ""
            keepers = []
        }
        function openFor(item, id, title, pluginId) {
            instanceId = id
            name = title
            plugin = pluginId || ""
            keepers = plugin !== "" ? Secrets.keepersFor(plugin) : []
            openFromMenu(item)
        }
        // Built on its first opening: never ahead.
        prewarmAfter: 0
        content: Component { ColumnLayout {
            spacing: 14
            SettingsForm {
                title: widgetSettings.name
                fields: Shell.layoutRevision >= 0 && widgetSettings.instanceId !== ""
                        ? Shell.widgetSettings(widgetSettings.instanceId) : []
                onEdited: (key, value) => Shell.setWidgetSetting(widgetSettings.instanceId, key, value)
            }
            Repeater {
                model: widgetSettings.keepers
                delegate: SecretsForm {
                    required property var modelData
                    objectName: "secrets:" + modelData.id
                    plugin: modelData.id
                    title: widgetSettings.keepers.length > 1 || modelData.id !== widgetSettings.plugin
                           ? qsTr("Keys for %1").arg(modelData.name) : qsTr("Keys")
                    Layout.fillWidth: true
                }
            }
        } }
    }

    MoreButton { inner: slot.name !== "end"; owner: slot; popup: overflowMenu }

    // "VPN: no connections on this computer": a widget's name and what it
    // waits for, as its tip, Narrator and the » menu say it.
    function waitWords(name, waits) {
        const words = waits || qsTr("Nothing to show now")
        return name + ": " + words.charAt(0).toLowerCase() + words.slice(1)
    }

    // A name clicked in the list of widgets. Here, not in the row: closing
    // the list empties it, and the row is gone before its next line.
    function addChosen(plugin) {
        catalogue.close()
        Shell.addWidget(plugin, surfaceIndex, name, -1)
    }

    // Edit mode: + adds a widget at the end of this slot.
    Item {
        id: add
        objectName: "add:" + slot.name
        visible: slot.editing && slot.surfaceIndex >= 0
        width: visible ? 22 : 0
        height: visible ? 22 : 0
        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: addHover.hovered ? Theme.colors.accent : "transparent"
            border.width: 1.5
            border.color: Theme.colors.accent
            Text {
                anchors.centerIn: parent
                text: "+"
                font.pixelSize: 15
                font.bold: true
                color: addHover.hovered ? Theme.colors.onAccent : Theme.colors.accent
            }
        }
        HoverHandler { id: addHover }
        TapHandler { onTapped: catalogue.openNear(add) }
        BarTip {
            visible: addHover.hovered && !catalogue.opened
            text: qsTr("Add a widget here")
        }

        Popover {
            id: catalogue
            objectName: "catalogue"
            padding: 6
            prewarmAfter: 0 // edit mode only: built on its first opening
            content: Component { ListView {
                implicitWidth: 340
                implicitHeight: Math.min(contentHeight, 420)
                clip: true
                model: catalogue.opened ? Shell.widgetCatalog() : []
                delegate: ItemDelegate {
                    id: choice
                    required property var modelData
                    objectName: "catalogue:" + modelData.id
                    width: ListView.view.width
                    // Its sign, its name, and one sentence: what it is, or -
                    // for a widget that may have nothing to show - whether it
                    // would show something on this computer now. The widget
                    // itself is asked, built out of sight for a moment; one
                    // whose service would go online or read files is not
                    // (it has no url here), and says what it waits for.
                    readonly property bool mayWait: !!modelData.waits
                    readonly property bool asked: mayWait && String(modelData.url) !== ""
                    property bool known: !asked
                    readonly property bool shows: probe.item !== null && probe.implicitWidth > 0 && probe.implicitHeight > 0
                    onShowsChanged: if (shows) known = true
                    readonly property string about: {
                        if (!mayWait)
                            return modelData.description
                        if (!known)
                            return " "
                        if (!shows)
                            return modelData.waits
                        // "Battery 54%: charging" under "Battery": the rest of it.
                        let tip = probe.item && typeof probe.item.tip === "string" ? probe.item.tip.split("\n")[0] : ""
                        if (tip.startsWith(modelData.name))
                            tip = tip.slice(modelData.name.length).replace(/^[\s:,-]+/, "")
                        // One that is a sentence of its own ("Disconnected: Z:") stays as it is.
                        return tip === "" ? qsTr("Ready") : tip.includes(": ") ? tip : qsTr("Ready: %1").arg(tip)
                    }
                    Timer {
                        interval: 1200
                        running: !choice.known && probe.status !== Loader.Loading
                        onTriggered: choice.known = true
                    }
                    Item {
                        width: 0
                        height: 0
                        clip: true
                        opacity: 0
                        enabled: false
                        Loader {
                            id: probe
                            active: choice.asked
                            asynchronous: true
                            source: choice.asked ? choice.modelData.url : ""
                        }
                    }
                    Accessible.name: modelData.name
                    Accessible.description: about
                    contentItem: Item {
                        implicitHeight: choiceWords.implicitHeight
                        WidgetGlyph {
                            anchors.verticalCenter: parent.verticalCenter
                            path: choice.modelData.glyph || ""
                            opacity: Theme.highContrast || !choice.asked || choice.shows ? 1 : 0.55
                        }
                        Column {
                            id: choiceWords
                            x: 32
                            width: parent.width - x
                            spacing: 1
                            Text {
                                width: parent.width
                                text: choice.modelData.name
                                elide: Text.ElideRight
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(13 * Theme.textScale)
                                font.weight: Font.DemiBold
                            }
                            Text {
                                objectName: "choiceState"
                                width: parent.width
                                text: choice.about
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                            }
                        }
                    }
                    onClicked: slot.addChosen(modelData.id)
                }
            } }
        }
    }

    // The »: opens the menu of the widgets that did not fit. A positioner
    // leaves it out while it has no size, so the slot shows one of the two.
    component MoreButton: ToolButton {
        id: more
        // Inline components do not see the file's ids: the slot and its menu come in.
        property bool inner: false
        property Item owner
        property Popup popup
        readonly property int count: owner ? owner.overflowCount : 0
        readonly property bool menuOpen: popup ? popup.opened : false
        objectName: inner && owner ? "more:" + owner.name : ""
        visible: inner && count > 0
        implicitWidth: visible ? owner.moreSize : 0
        implicitHeight: visible ? owner.moreSize : 0
        onClicked: menuOpen ? popup.close() : popup.show(more)
        Accessible.name: qsTr("%n more widget(s)", "", count)
        contentItem: Text {
            text: "»"
            rotation: more.owner && more.owner.vertical ? 90 : 0
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: more.owner && more.owner.compact ? 14 : 17
        }
        background: Rectangle {
            radius: Theme.metrics.radiusSmall
            color: Theme.colors.highlight
            opacity: more.hovered || more.menuOpen ? 0.7 : 0
        }
        BarTip {
            visible: more.hovered && !more.menuOpen
            text: qsTr("%n more widget(s)", "", more.count)
        }
    }

    // The widgets that did not fit, working as on the bar. They are built
    // only while the menu is up; in edit mode it lists them with a remove.
    Popover {
        id: overflowMenu
        objectName: "overflowPopup"
        padding: 8
        property bool live: false
        function show(item) {
            live = true
            openNear(item)
        }
        onClosed: live = false

        contentItem: Column {
            spacing: 6
            Text {
                text: slot.editing ? qsTr("Does not fit on the bar - remove or move something to make room")
                                   : qsTr("Does not fit on the bar")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            Repeater {
                model: overflowMenu.live ? slot.overflowItems : []
                delegate: Row {
                    id: entry
                    required property var modelData
                    spacing: 8

                    Loader {
                        id: entryLoader
                        objectName: "overflow:" + entry.modelData.instanceId
                        anchors.verticalCenter: parent.verticalCenter
                        active: !slot.editing && !entry.modelData.error
                        source: entry.modelData.url || ""
                        width: implicitWidth
                        height: implicitHeight
                        // The same as the slot tells the widget on the bar.
                        onLoaded: {
                            const given = { settings: entry.modelData.settings, vertical: false, compact: slot.compact,
                                            screen: entry.modelData.screen }
                            for (const key in given) {
                                if (key in item)
                                    item[key] = given[key]
                            }
                            slot.follow(item, false)
                        }
                    }
                    // Kept although it has nothing to show: what it waits for.
                    Text {
                        visible: !slot.editing && !entry.modelData.error && entryLoader.item !== null
                                 && (entryLoader.implicitWidth <= 0 || entryLoader.implicitHeight <= 0)
                        anchors.verticalCenter: parent.verticalCenter
                        text: slot.waitWords(entry.modelData.name || entry.modelData.plugin, entry.modelData.waits)
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                    }
                    Text {
                        visible: slot.editing || !!entry.modelData.error
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.modelData.name || entry.modelData.plugin
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                    }
                    ToolButton {
                        objectName: "overflowRemove:" + entry.modelData.instanceId
                        visible: slot.editing
                        anchors.verticalCenter: parent.verticalCenter
                        text: "✕"
                        Accessible.name: qsTr("Remove %1").arg(entry.modelData.name || entry.modelData.plugin)
                        onClicked: Shell.removeWidget(entry.modelData.instanceId)
                        ToolTip.text: qsTr("Remove")
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                    }
                }
            }
        }
    }
}
