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

// The notification area (tray/1). Pinned icons sit on the bar; the rest are
// a click away in a popover, where a pin button moves an icon to the bar.
// Clicks go to the app as if its icon were in Explorer's tray: left, right
// (the app's own menu), middle, double, and the wheel.
// An icon carries its app's badge (windows/1.1: what the app puts on its
// taskbar button, unread mail say), matched by the icon's appIds (tray/1.1),
// and a dot when the app asks for attention (tray/1.1 "attention").
// Settings: pinned (comma-separated icon ids to start with), showAll.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    // The bar's icon size (0: the tray's own 18 px), kept to what a status
    // icon still looks right at; the overflow card keeps 18 px.
    property int barIconSize: 0
    readonly property int picturePixels: barIconSize > 0 ? Math.max(14, Math.min(barIconSize, 32)) : 18

    readonly property var tray: Services.get("tray", 1)
    readonly property string iconFont: Qt.fontFamilies().indexOf("Segoe Fluent Icons") >= 0 ? "Segoe Fluent Icons"
                                     : Qt.fontFamilies().indexOf("Segoe MDL2 Assets") >= 0 ? "Segoe MDL2 Assets" : ""
    readonly property bool ready: tray !== null && tray.available
    // tray/1.0's "where the pointer is" (x and y both -1): the provider
    // takes the pointer's physical position, right on any monitor and scale.
    // Every other point is a real screen point, negative ones included.
    readonly property int atPointer: -1
    // Touch (docs/touch.md): a finger held on an icon is its right click, the
    // app's own menu; Windows puts the pointer where the finger is, so
    // atPointer holds. The slot leaves this widget's holds to it.
    readonly property bool handlesTouchHold: true
    readonly property var icons: ready && tray.icons ? tray.icons.filter(i => !i.hidden) : []

    // Badges (windows/1.1) by window, and each window's appId - read only
    // while there are badges, and only from a tray/1.1 provider (appIds).
    readonly property bool matchesApps: icons.some(i => i.appIds !== undefined)
    readonly property var win: matchesApps ? Services.get("windows", 1) : null
    readonly property var badgeMap: win && win.badges ? win.badges : ({})
    readonly property bool anyBadge: Object.keys(badgeMap).length > 0
    property var windowApps: ({}) // windowId -> appId
    function readWindows() {
        const map = {}
        for (let i = 0; i < windowSource.count; ++i) {
            const w = windowSource.objectAt(i)
            if (w && w.appId === undefined)
                return // on its way from the other process: read again then
            if (w)
                map[String(w.windowId)] = w.appId
        }
        windowApps = map
    }
    Instantiator {
        id: windowSource
        model: root.anyBadge && root.win ? root.win.windows : null
        delegate: QtObject {
            required property var windowId
            required property var appId
            onAppIdChanged: Qt.callLater(root.readWindows)
        }
        onObjectAdded: Qt.callLater(root.readWindows)
        onObjectRemoved: Qt.callLater(root.readWindows)
    }
    // The first badge on a window of the icon's app; null without one.
    function badgeOf(icon) {
        if (!anyBadge || !icon)
            return null
        const ids = icon.appIds || [icon.appId]
        for (const windowId in badgeMap)
            if (ids.indexOf(windowApps[windowId]) >= 0)
                return badgeMap[windowId]
        return null
    }

    // The user's pins, kept in the shell's state (shared by every tray
    // widget, one per monitor); the layout's "pinned" seeds them the first time.
    // The slot hands settings over after loading the widget, so seed then.
    onSettingsChanged: {
        if (String(Shell.state("tray", "seeded", "false")) !== "true" && "pinned" in root.settings) {
            Shell.setState("tray", "pinned", root.settings.pinned || "")
            Shell.setState("tray", "seeded", "true")
        }
    }
    readonly property string pinnedText: Shell.stateRevision >= 0 ? String(Shell.state("tray", "pinned", "")) : ""
    // Comma-separated; an icon id with a comma in it (an exe path may have
    // one) is kept with the comma as %2C (and % as %25), so it stays one
    // pin. Ids written before had neither, so they read the same.
    function pinText(id) { return String(id).replace(/%/g, "%25").replace(/,/g, "%2C") }
    function pinId(text) { return String(text).replace(/%2C/gi, ",").replace(/%25/g, "%") }
    readonly property var pins: pinnedText === "" ? [] : pinnedText.split(",").map(pinId)
    function isPinned(id) { return root.settings.showAll === true || pins.indexOf(id) >= 0 }
    function setPinned(id, on) {
        const list = pins.filter(p => p !== id)
        if (on)
            list.push(id)
        Shell.setState("tray", "pinned", list.map(pinText).join(","))
    }
    readonly property var shown: icons.filter(i => isPinned(i.iconId))
    readonly property var overflow: icons.filter(i => !isPinned(i.iconId))
    readonly property bool attention: overflow.some(i => i.blinking || i.attention === true || badgeOf(i) !== null)
    // The Repeaters get only the ids, as a string that changes only when
    // icons come, go or move: a new tooltip or picture then updates the
    // icon in place instead of building every icon again.
    readonly property string shownIds: shown.map(i => i.iconId).join("\n")
    // The popover's order: icons asking for attention first, then the
    // pinned ones as they sit on the bar, then the rest by name. While it is
    // open every line stays where it was: with a pin the lines moved under
    // the pointer, and the next click pinned another icon.
    property var heldOrder: []
    function asks(i) { return i.blinking === true || i.attention === true || badgeOf(i) !== null }
    function label(i) { return String(i.tooltip || "").split("\n")[0] || i.appName || "" }
    readonly property string popupIds: {
        const byName = (a, b) => label(a).localeCompare(label(b))
        const pinned = icons.filter(i => isPinned(i.iconId) && !asks(i))
            .sort((a, b) => pins.indexOf(a.iconId) - pins.indexOf(b.iconId))
        const first = icons.filter(i => asks(i)).sort(byName)
        const rest = icons.filter(i => !isPinned(i.iconId) && !asks(i)).sort(byName)
        const usual = first.concat(pinned, rest).map(i => i.iconId)
        const held = heldOrder.filter(id => usual.indexOf(id) >= 0)
        return held.concat(usual.filter(id => held.indexOf(id) < 0)).join("\n")
    }
    function iconById(id) {
        for (const i of icons)
            if (i.iconId === id)
                return i
        return ({ iconId: id, tooltip: "", iconUrl: "", appName: "" })
    }

    function openPopup(keyboard) {
        popupByKeyboard = keyboard === true
        popupIndex = 0
        popup.openNear(root, keyboard === true)
    }

    // The overflow from the keyboard (Enter or Shift+F10 on the chevron):
    // Up and Down (Left and Right too) go from icon to icon, Home and End to
    // the first and last; Enter or Space is the app's click and Shift+F10 or
    // the menu key its menu, at the icon; Tab reaches the pin buttons (Space
    // pins); Esc closes it with the keyboard back on the chevron.
    property bool popupByKeyboard: false
    property int popupIndex: 0
    // The line the keyboard is on is kept in view when the card scrolls.
    onPopupIndexChanged: if (popup.opened) Qt.callLater(() => popup.showItem(popupRepeater.itemAt(popupIndex)))
    function popupKeyPress(event) {
        const n = popupRepeater.count
        if (n === 0)
            return false
        const menuKey = event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Left)
            popupIndex = Math.max(0, Math.min(n - 1, popupIndex - 1))
        else if (event.key === Qt.Key_Down || event.key === Qt.Key_Right)
            popupIndex = Math.min(n - 1, popupIndex + 1)
        else if (event.key === Qt.Key_Home)
            popupIndex = 0
        else if (event.key === Qt.Key_End)
            popupIndex = n - 1
        else if (menuKey || event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            const line = popupRepeater.itemAt(Math.min(popupIndex, n - 1))
            if (!line)
                return false
            // At the icon, before the card goes; then the app's menu or
            // window takes over, as after a click.
            line.iconItem.keyAction(menuKey ? "menu" : "activate")
            popup.close()
            return true
        } else {
            return false
        }
        popupList.forceActiveFocus(Qt.TabFocusReason) // off a pin button, back to the icons
        return true
    }
    // A pin button pressed from the keyboard: the keyboard stays on that
    // icon's pin button, also when the lines are made anew.
    function pinByKeys(id, on) {
        setPinned(id, on)
        Qt.callLater(() => {
            for (let i = 0; i < popupRepeater.count; ++i) {
                const line = popupRepeater.itemAt(i)
                if (line && line.modelData === id) {
                    root.popupIndex = i
                    if (popup.opened)
                        line.pinItem.forceActiveFocus(Qt.TabFocusReason)
                    return
                }
            }
        })
    }
    function backToChevron() {
        if (root.keyNavigating && more.visible) {
            root.forceActiveFocus(Qt.PopupFocusReason)
            root.keyItem = more
        }
    }

    // This monitor's id (the slot gives it): Win+B goes to the tray on the
    // monitor of the window in front.
    property string screen
    // Win+B: the keyboard into the tray. Taken from the system only when the
    // shell replaces the taskbar (Explorer's has it otherwise); `ushellnt
    // msg focus tray` reaches it either way. No Win+1..0 here.
    WinNumbers {
        screen: root.screen
        numbers: false
        letters: "B"
        takeLetters: Shell.replacesTaskbar && !Shell.kiosk
        onLetterPressed: letter => {
            if (!Shell.kiosk)
                root.keyboardEnter()
        }
    }

    // Keyboard (Win+B, Tab from the widget before): arrows move between the
    // icons and the overflow chevron, Enter or Space is the app's click,
    // Shift+F10 or the menu key its own menu, at the icon; Esc gives the
    // keyboard back to the window that had it. Tab goes on to the bar's next
    // widget.
    readonly property bool keyNavigating: Shell.keyboardBar !== null && Shell.keyboardBar === root.Window.window
    property Item keyItem: null
    activeFocusOnTab: keyNavigating && visible
    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Notification area")

    function keyItems() {
        const out = []
        for (let i = 0; i < row.children.length; ++i) {
            const c = row.children[i]
            if (c.visible && (c.trayKeyTarget === true || c === more))
                out.push(c)
        }
        return out
    }
    function keyboardEnter() {
        const items = keyItems()
        if (items.length === 0 || Shell.editMode || !Shell.takeKeys(root))
            return false
        keyItem = items[0]
        return true
    }
    function moveKey(to) {
        const items = keyItems()
        if (items.length === 0)
            return
        const i = items.indexOf(keyItem)
        keyItem = items[to === "first" ? 0 : to === "last" ? items.length - 1
                        : Math.max(0, Math.min(items.length - 1, (i < 0 ? 0 : i) + to))]
    }
    onActiveFocusChanged: {
        if (activeFocus && !keyItem) {
            const items = keyItems()
            keyItem = items.length > 0 ? items[0] : null
        } else if (!activeFocus) {
            keyItem = null
        }
    }
    Keys.onPressed: event => {
        // Where the system leaves the keys with the bar while the overflow
        // is open from the keyboard: they are the overflow's all the same.
        if (popup.opened && popupByKeyboard) {
            if (event.key === Qt.Key_Escape)
                popup.close()
            else if (!root.popupKeyPress(event))
                return
            event.accepted = true
            return
        }
        if (!keyItem)
            return
        const menuKey = event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))
        const press = event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space
        if (event.key === Qt.Key_Left || event.key === Qt.Key_Up)
            moveKey(-1)
        else if (event.key === Qt.Key_Right || event.key === Qt.Key_Down)
            moveKey(1)
        else if (event.key === Qt.Key_Home)
            moveKey("first")
        else if (event.key === Qt.Key_End)
            moveKey("last")
        else if ((menuKey || press) && keyItem === more)
            popup.opened ? popup.close() : root.openPopup(true)
        else if (menuKey)
            keyItem.keyAction("menu")
        else if (press)
            keyItem.keyAction("activate")
        else if (event.key === Qt.Key_Escape)
            Shell.giveKeysBack(true)
        else
            return // Tab and the rest: on to the bar
        event.accepted = true
    }

    // Not in kiosk mode, where an icon and its menu open nothing.
    visible: ready && icons.length > 0 && !Shell.kiosk
    implicitWidth: visible ? row.implicitWidth + 4 : 0
    implicitHeight: row.implicitHeight

    Grid {
        id: row
        anchors.centerIn: parent
        columns: root.vertical ? 1 : -1
        rows: root.vertical ? -1 : 1
        spacing: 2

        Repeater {
            model: root.shownIds === "" ? [] : root.shownIds.split("\n")
            delegate: TrayIcon { required property string modelData; icon: root.iconById(modelData) }
        }

        // The overflow: a chevron pointing away from the edge.
        ToolButton {
            id: more
            objectName: "trayMore"
            Accessible.name: qsTr("%n more icon(s)", "", root.overflow.length)
            // The keyboard on it (see keyItems): the same ring as an icon's.
            Rectangle {
                visible: root.keyItem === more && root.activeFocus
                anchors.fill: parent
                radius: Theme.metrics.radiusSmall
                color: "transparent"
                border.width: 2
                border.color: Theme.colors.accent
                z: 30
            }
            visible: root.overflow.length > 0
            implicitWidth: 26
            implicitHeight: root.picturePixels + 10
            onClicked: popup.opened ? popup.close() : root.openPopup()
            // A chevron pointing away from the bar's edge (up on a bottom bar).
            contentItem: Item {
                Shape {
                    anchors.centerIn: parent
                    width: 10
                    height: 6
                    rotation: root.vertical ? 90 : 0
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeWidth: 1.6
                        strokeColor: Theme.colors.text
                        fillColor: "transparent"
                        capStyle: ShapePath.RoundCap
                        joinStyle: ShapePath.RoundJoin
                        startX: 0; startY: 6
                        PathLine { x: 5; y: 1 }
                        PathLine { x: 10; y: 6 }
                    }
                }
            }
            background: Rectangle {
                radius: Theme.metrics.radiusSmall
                color: Theme.colors.highlight
                opacity: more.hovered || popup.opened ? 0.7 : 0
            }
            // A blinking icon in the overflow shows as a dot here.
            Rectangle {
                visible: root.attention
                width: 6; height: 6; radius: 3
                anchors { right: parent.right; top: parent.top; margins: 3 }
                color: Theme.colors.error
            }
            BarTip {
                objectName: "moreTip"
                text: qsTr("%n more icon(s)", "", root.overflow.length)
                visible: more.hovered && !popup.opened
            }
        }
    }

    Popover {
        id: popup
        objectName: "trayPopup"
        padding: 8
        keyboardItem: popupList
        onAboutToShow: root.heldOrder = root.popupIds.split("\n")
        onClosed: {
            root.heldOrder = []
            if (root.popupByKeyboard) {
                root.popupByKeyboard = false
                Qt.callLater(root.backToChevron)
            }
        }
        card: ColumnLayout {
            id: popupList
            objectName: "trayPopupKeys"
            spacing: 2
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Tray")
            Keys.onPressed: event => { if (root.popupKeyPress(event)) event.accepted = true }
            Text {
                Layout.leftMargin: 6
                Layout.bottomMargin: 4
                text: qsTr("Tray")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            Repeater {
                id: popupRepeater
                objectName: "trayPopupList"
                model: root.popupIds === "" ? [] : root.popupIds.split("\n")
                // An item round the row: the ring for the keyboard goes
                // over it without taking a place in the row.
                delegate: Item {
                    id: line
                    required property string modelData
                    required property int index
                    readonly property var icon: root.iconById(modelData)
                    readonly property Item iconItem: lineIcon
                    readonly property Item pinItem: pinButton
                    readonly property bool keyFocused: popupList.activeFocus && root.popupIndex === index
                    objectName: "trayLine:" + modelData
                    implicitWidth: lineRow.implicitWidth
                    implicitHeight: lineRow.implicitHeight
                    Accessible.role: Accessible.ListItem
                    Accessible.name: (line.icon.tooltip.split("\n")[0] || line.icon.appName)
                                     + (root.isPinned(line.modelData) ? ", " + qsTr("pinned to the bar") : "")
                    Accessible.focusable: true
                    Accessible.focused: keyFocused
                    Accessible.selected: keyFocused
                    Accessible.onPressAction: lineIcon.keyAction("activate")
                    RowLayout {
                        id: lineRow
                        anchors.fill: parent
                        spacing: 6
                        TrayIcon {
                            id: lineIcon
                            icon: line.icon
                            inPopup: true
                        }
                        Text {
                            Layout.preferredWidth: 200
                            // The tooltip says what the icon is; Explorer has several icons.
                            // An app's own words: never read as rich text.
                            textFormat: Text.PlainText
                            text: line.icon.tooltip.split("\n")[0] || line.icon.appName
                            elide: Text.ElideRight
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                        }
                        ToolButton {
                            objectName: "pin:" + line.modelData
                            enabled: root.settings.showAll !== true
                            checkable: true
                            checked: root.isPinned(line.modelData)
                            id: pinButton
                            onToggled: {
                                root.setPinned(line.modelData, checked)
                                checked = Qt.binding(() => root.isPinned(line.modelData)) // the click let go of it
                            }
                            // Enter on a pin button (Tab) pins, as Space does -
                            // not the line's icon (the list's Enter) - and the
                            // keyboard stays on that pin button.
                            Keys.onReturnPressed: event => { if (enabled) root.pinByKeys(line.modelData, !checked); event.accepted = true }
                            Keys.onEnterPressed: event => { if (enabled) root.pinByKeys(line.modelData, !checked); event.accepted = true }
                            Keys.onSpacePressed: event => { if (enabled) root.pinByKeys(line.modelData, !checked); event.accepted = true }
                            // Segoe Fluent Icons' Pin / Unpin where there is the font.
                            text: root.iconFont !== "" ? (checked ? "\uE77A" : "\uE718")
                                                       : (checked ? qsTr("Unpin") : qsTr("Pin"))
                            font.family: root.iconFont !== "" ? root.iconFont : Theme.fonts.ui
                            font.pixelSize: root.iconFont !== "" ? 14 : Math.round(12 * Theme.textScale) // the words grow, the glyph keeps its size
                            Accessible.name: checked ? qsTr("Unpin from the bar") : qsTr("Pin to the bar")
                            ToolTip.text: checked ? qsTr("Unpin from the bar") : qsTr("Pin to the bar")
                            ToolTip.visible: hovered
                            ToolTip.delay: 500
                        }
                    }
                    // The keyboard on this line: a ring round it.
                    Rectangle {
                        objectName: "trayLineRing:" + line.modelData
                        visible: line.keyFocused
                        anchors.fill: parent
                        anchors.margins: -2
                        radius: Theme.metrics.radiusSmall
                        color: "transparent"
                        border.width: 2
                        border.color: Theme.colors.accent
                        z: 30
                    }
                }
            }
        }
    }

    // One tray icon: the picture, the app's tooltip, every click passed on.
    component TrayIcon: Item {
        id: ti
        property var icon
        property bool inPopup: false
        objectName: "tray:" + icon.iconId
        readonly property int pixels: inPopup ? 18 : root.picturePixels
        readonly property var badge: root.badgeOf(icon)
        implicitWidth: pixels + 10
        implicitHeight: pixels + 10

        // For the keyboard (see keyItems): an icon on the bar it can go to.
        readonly property bool trayKeyTarget: !inPopup
        readonly property bool keyFocused: root.keyItem === ti && root.activeFocus
        // From the keyboard: the app's click or menu at the icon itself
        // (physical pixels, as tray/1 wants), not at the pointer.
        function keyAction(kind) {
            if (!root.ready)
                return
            const p = Shell.physicalPoint(ti)
            if (kind === "menu")
                root.tray.contextMenu(ti.icon.iconId, p.x, p.y)
            else
                root.tray.activate(ti.icon.iconId, p.x, p.y)
        }
        Accessible.role: Accessible.Button
        Accessible.name: ti.icon.tooltip || ti.icon.appName || ""
        Accessible.focusable: !inPopup
        Accessible.focused: ti.keyFocused
        Accessible.onPressAction: keyAction("activate")
        Rectangle {
            objectName: "trayFocusRing:" + ti.icon.iconId
            visible: ti.keyFocused
            anchors.fill: parent
            radius: Theme.metrics.radiusSmall
            color: "transparent"
            border.width: Theme.metrics.focusWidth || 2
            border.color: Theme.colors.focus || Theme.colors.accent
            z: 30
        }

        Rectangle {
            anchors.fill: parent
            radius: Theme.metrics.radiusSmall
            color: Theme.colors.highlight
            opacity: hover.hovered ? 0.7 : 0
        }
        Image {
            id: picture
            anchors.centerIn: parent
            width: ti.pixels
            height: ti.pixels
            source: ti.icon.iconUrl
            sourceSize: Qt.size(32, 32)
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
            // A white-only icon disappears on a light surface: tint it. In
            // high contrast always: symbolic icons take the text colour.
            visible: !(ti.icon.monochrome && (!Theme.dark || Theme.highContrast))
        }
        // Drawn again in the text colour (a Canvas, not a shader effect:
        // it works with the software renderer too).
        Canvas {
            id: tinted
            anchors.fill: picture
            visible: ti.icon.monochrome && (!Theme.dark || Theme.highContrast)
            readonly property url src: ti.icon.iconUrl
            readonly property color tint: Theme.colors.text
            onSrcChanged: if (visible) loadImage(src)
            onTintChanged: requestPaint()
            onVisibleChanged: if (visible) { loadImage(src); requestPaint() }
            onImageLoaded: requestPaint()
            Component.onCompleted: if (visible) loadImage(src)
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                if (!isImageLoaded(src))
                    return
                ctx.drawImage(src, 0, 0, width, height)
                ctx.globalCompositeOperation = "source-in"
                ctx.fillStyle = tint
                ctx.fillRect(0, 0, width, height)
            }
        }
        // Blinking for attention: a slow pulse, or a dot without animations.
        // Only while it can be seen: not in the closed popover (the chevron's
        // dot says it there) nor on a hidden bar, nor while nobody can see
        // any bar (locked, the displays dark) - nothing runs at rest.
        readonly property bool seen: (!ti.inPopup || popup.opened) && ti.Window.window !== null && ti.Window.window.visible
                                     && !Shell.unseen
        SequentialAnimation on opacity {
            running: ti.icon.blinking && !Theme.reduceMotion && ti.seen
            loops: Animation.Infinite
            alwaysRunToEnd: true
            NumberAnimation { to: 0.35; duration: 500 }
            NumberAnimation { to: 1; duration: 500 }
        }
        Rectangle {
            visible: ti.icon.blinking && Theme.reduceMotion
            width: 6; height: 6; radius: 3
            anchors { right: parent.right; top: parent.top; margins: 2 }
            color: Theme.colors.error
        }
        // The app asks for attention (StatusNotifierItem's NeedsAttention).
        Rectangle {
            objectName: "trayAttention:" + ti.icon.iconId
            visible: ti.icon.attention === true && !(ti.icon.blinking && Theme.reduceMotion)
            width: 6; height: 6; radius: 3
            anchors { right: parent.right; top: parent.top; margins: 2 }
            color: Theme.colors.accent
        }
        // The app's badge from its taskbar button, on the bottom corner: its
        // own picture, else a dot.
        Item {
            objectName: "trayBadge:" + ti.icon.iconId
            visible: ti.badge !== null
            width: Math.max(8, Math.round(ti.pixels * 0.55))
            height: width
            anchors { right: parent.right; bottom: parent.bottom; margins: 1 }
            Image {
                id: badgePicture
                anchors.fill: parent
                source: ti.badge && ti.badge.iconUrl ? ti.badge.iconUrl : ""
                sourceSize: Qt.size(32, 32)
                fillMode: Image.PreserveAspectFit
                smooth: true
            }
            Rectangle {
                visible: badgePicture.status !== Image.Ready
                anchors.centerIn: parent
                width: 7; height: 7; radius: 3.5
                color: Theme.colors.error
                border.color: Theme.colors.card
                border.width: 1
            }
        }

        HoverHandler {
            id: hover
            onHoveredChanged: if (root.ready) root.tray.hover(ti.icon.iconId, hovered, root.atPointer, root.atPointer)
        }
        TapHandler {
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
            onTapped: (point, button) => {
                if (!root.ready)
                    return
                // The app's menu or window takes over: our popup steps aside.
                if (ti.inPopup && button !== Qt.MiddleButton)
                    popup.close()
                if (button === Qt.RightButton)
                    root.tray.contextMenu(ti.icon.iconId, root.atPointer, root.atPointer)
                else if (button === Qt.MiddleButton)
                    root.tray.middleClick(ti.icon.iconId, root.atPointer, root.atPointer)
                else
                    root.tray.activate(ti.icon.iconId, root.atPointer, root.atPointer)
            }
            onDoubleTapped: (point, button) => {
                if (root.ready && button === Qt.LeftButton)
                    root.tray.doubleClick(ti.icon.iconId, root.atPointer, root.atPointer)
            }
            // A finger held on the icon: its right click (no tap follows).
            onLongPressed: {
                if (!root.ready || !point.device || point.device.type !== PointerDevice.TouchScreen)
                    return
                if (ti.inPopup)
                    popup.close()
                root.tray.contextMenu(ti.icon.iconId, root.atPointer, root.atPointer)
            }
        }
        WheelHandler {
            onWheel: event => { if (root.ready) root.tray.wheel(ti.icon.iconId, event.angleDelta.y) }
        }
        BarTip {
            id: tip
            objectName: "trayTip:" + ti.icon.iconId
            // showTip false: the app draws its own hover card (a version 4
            // app without NIF_SHOWTIP, as with Explorer); the badge still says its part.
            readonly property string appTip: ti.icon.showTip === false ? "" : (ti.icon.tooltip || "")
            visible: hover.hovered && !ti.inPopup && text !== ""
            text: appTip + (ti.badge && ti.badge.description ? (appTip !== "" ? "\n" : "") + ti.badge.description : "")
            // The app's words as they are: "<b>" or "<img src=...>" in a
            // tooltip is text, never rich text (no markup, nothing loaded).
            contentItem: Text {
                text: tip.text
                textFormat: Text.PlainText
                font: tip.font
                wrapMode: Text.Wrap
                color: tip.palette.toolTipText
            }
        }
    }
}
