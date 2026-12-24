// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme
import "grid.js" as Grid

// Workspaces (workspaces/1): one button per virtual desktop or tiling
// workspace of this bar's screen - its name or number, filled while shown,
// a dot when it has windows, red when a window on it asks for attention.
// A click shows it, the wheel steps through them; the right button makes a
// new one, renames one, or sends the window in front there - what the
// backend can do. No room while there is nothing to show.
//
// The workspace grid (experimental, settings gridColumns / gridWrap /
// gridKeys): the workspaces in rows of gridColumns cells (grid.js), the
// wheel moving up and down a row and, with Shift or sideways, along it;
// with gridWrap a step off an edge comes back on the other side. An
// overview (the menu, a middle click, Enter from the bar's keyboard) shows
// them all as a grid, the arrows moving in it. Ctrl+Win+arrows move in the
// grid too, only when gridKeys is on and the shell replaces the taskbar
// (Explorer's own keys move in a line). The grid is how the shell lays the
// workspaces out and moves between them: switching is still the backend's
// (Windows: its documented steps, workspaces/1).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var workspaces: Services.get("workspaces", 1)
    readonly property bool ready: workspaces !== null && workspaces.available
    readonly property var features: ready && workspaces.features ? workspaces.features : []
    readonly property var all: ready && workspaces.workspaces ? workspaces.workspaces : []
    // This screen's, or those that span every screen; all of them when no
    // name matches (a backend that names monitors its own way).
    readonly property var mine: {
        const here = all.filter(w => w.monitor === "" || w.monitor === screen)
        return here.length > 0 ? here : all
    }
    // The grid: its columns (0: none, one row as before), wrap-around.
    readonly property int columns: Math.max(0, Math.min(9, Math.floor(Number(settings.gridColumns) || 0)))
    readonly property bool gridOn: columns > 0
    readonly property bool wrap: settings.gridWrap !== false
    readonly property int gridRows: Grid.rows(mine.length, columns)
    // Cells too small for a label once the grid has more than one row in
    // the bar: filled for the one shown; the name in the tooltip and for
    // screen readers.
    readonly property bool tiny: gridOn && gridRows > 1
    // In the grid every workspace keeps its cell, so none is hidden.
    readonly property var shownList: settings.hideEmpty === true && !gridOn
                                     ? mine.filter(w => w.shown || w.windows !== 0 || w.urgent) : mine
    readonly property bool showNames: settings.names !== false
    // Touch (docs/touch.md): a finger held on a workspace is its right
    // click, the workspace's menu there; the slot leaves the holds to it.
    readonly property bool handlesTouchHold: true
    // Where the keyboard's workspace is in `mine`: the focused one, else
    // the one shown, else the first.
    readonly property int currentIndex: {
        let shown = -1
        for (let i = 0; i < mine.length; ++i) {
            if (mine[i].focused)
                return i
            if (shown < 0 && mine[i].shown)
                shown = i
        }
        return shown >= 0 ? shown : (mine.length > 0 ? 0 : -1)
    }

    // Text on the accent: the theme's own choice (the more legible of white
    // and black, or what the colour scheme says).
    readonly property color onAccent: Theme.colors.onAccent

    function label(w) {
        return showNames && w.name ? w.name : String(w.index)
    }
    // For screen readers and a tiny cell's tooltip: always says which.
    function spoken(w) {
        let text = w.name ? qsTr("Workspace %1: %2").arg(w.index).arg(w.name) : qsTr("Workspace %1").arg(w.index)
        if (w.shown)
            text += ", " + qsTr("shown")
        if (w.urgent)
            text += ", " + qsTr("asks for attention")
        return text
    }

    // One step in the grid ("left", "right", "up", "down"); without a grid
    // the backend's own step (the next or previous, wrapping).
    function go(direction) {
        if (!ready || mine.length === 0)
            return
        if (!gridOn) {
            workspaces.step(direction === "left" || direction === "up" ? -1 : 1)
            return
        }
        const from = currentIndex
        const to = Grid.neighbour(from, direction, mine.length, columns, wrap)
        if (to >= 0 && to !== from)
            workspaces.switchTo(mine[to].id)
    }
    function show(w) {
        if (w && w.id && (!w.shown || !w.focused))
            workspaces.switchTo(w.id)
    }
    function openOverview(focusBack) {
        if (overview.opened)
            overview.close()
        else
            overview.openNear(root, focusBack)
    }
    // The bar's keyboard (Enter on the widget): the overview, arrows in it.
    function keyboardActivate(tile) { openOverview(tile || true) }

    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Workspaces")
    Accessible.description: currentIndex >= 0 ? spoken(mine[currentIndex]) : ""

    // Ctrl+Win+arrows for the grid (the core takes them from Explorer only
    // while asked; the provider's own presses still reach Explorer).
    WinNumbers {
        screen: root.screen
        numbers: false
        takeArrows: root.gridOn && root.settings.gridKeys === true && Shell.replacesTaskbar && !Shell.kiosk
        onArrowPressed: direction => root.go(direction)
    }

    visible: shownList.length > 0
    implicitWidth: visible ? row.implicitWidth + 6 : 0
    implicitHeight: visible ? row.implicitHeight + 4 : 0

    GridLayout {
        id: row
        anchors.centerIn: parent
        // The grid's columns in either bar; else one row (one column in a
        // vertical bar).
        flow: GridLayout.LeftToRight
        rows: root.gridOn || root.vertical ? -1 : 1
        columns: root.gridOn ? root.columns : root.vertical ? 1 : -1
        rowSpacing: root.tiny ? 2 : 3
        columnSpacing: root.tiny ? 2 : 3
        Repeater {
            model: root.shownList.length
            delegate: Rectangle {
                id: pill
                required property int index
                readonly property var w: root.shownList[index] || ({ id: "", name: "", index: 0, shown: false, focused: false, windows: 0, urgent: false })
                objectName: "workspace:" + w.id
                readonly property color tone: w.urgent ? Theme.colors.error : Theme.colors.accent
                implicitWidth: root.tiny ? (root.compact ? 10 : 14) : Math.max(root.compact ? 18 : 22, text.implicitWidth + 12)
                implicitHeight: root.tiny ? (root.gridRows > 2 ? 5 : (root.compact ? 7 : 9)) : (root.compact ? 18 : 22)
                Accessible.role: Accessible.Button
                Accessible.name: root.spoken(w)
                Accessible.onPressAction: root.show(w)
                radius: height / 2
                color: w.shown ? Qt.alpha(tone, w.focused ? 0.9 : 0.45)
                     : w.urgent ? Qt.alpha(tone, 0.25)
                     : hover.hovered ? Qt.alpha(Theme.colors.text, 0.12) : "transparent"
                border.width: w.shown || w.urgent ? 0 : 1
                border.color: Qt.alpha(Theme.colors.text, 0.25)
                Text {
                    id: text
                    visible: !root.tiny
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: pill.w.windows > 0 ? -1 : 0
                    text: root.label(pill.w)
                    color: pill.w.shown ? root.onAccent : pill.w.urgent ? Theme.colors.error : Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round((root.compact ? 10 : 11) * Theme.barTextScale)
                    font.bold: pill.w.focused
                    elide: Text.ElideRight
                    width: Math.min(implicitWidth, 120)
                }
                // Windows on it.
                Rectangle {
                    visible: pill.w.windows > 0 && !root.tiny
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 2
                    width: 3
                    height: 3
                    radius: 1.5
                    color: text.color
                }
                HoverHandler { id: hover }
                BarTip {
                    visible: hover.hovered && !root.menuUp && (root.tiny || (pill.w.name !== "" && !root.showNames))
                    text: root.tiny ? root.spoken(pill.w) : pill.w.name
                }
                TapHandler {
                    acceptedButtons: Qt.LeftButton
                    onTapped: root.show(pill.w)
                }
                TapHandler {
                    acceptedButtons: Qt.MiddleButton
                    acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
                    onTapped: root.openOverview()
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
                    onTapped: menuComponent.createObject(root, { target: pill.w }).popup()
                }
                TouchHold {
                    onHeld: p => menuComponent.createObject(root, { target: pill.w }).popup(pill, p.x, p.y)
                }
            }
        }
    }

    // The wheel: without a grid, the next (down) or previous (up). In the
    // grid, down and up a row; with Shift, or a sideways wheel, along it
    // (down or right: the next column).
    // Two handlers: a WheelHandler takes only its own direction (the other
    // one just for 0.1 s after a turn of its own), and a turn both take
    // counts once.
    QtObject {
        id: wheelTurns
        property real rest: 0
        property bool sideways: false
        function turned(event) {
            if (!root.ready)
                return
            const along = event.angleDelta.y === 0 || (event.modifiers & Qt.ShiftModifier) !== 0
            if (along !== sideways) {
                sideways = along
                rest = 0
            }
            rest += (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x) / 120
            const notches = Math.trunc(rest)
            if (notches === 0)
                return
            rest -= notches
            if (!root.gridOn)
                root.workspaces.step(notches > 0 ? -1 : 1)
            else if (along)
                root.go(notches > 0 ? "left" : "right")
            else
                root.go(notches > 0 ? "up" : "down")
        }
    }
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedModifiers: Qt.KeyboardModifierMask
        onWheel: event => {
            if (event.angleDelta.y !== 0)
                wheelTurns.turned(event)
        }
    }
    WheelHandler {
        orientation: Qt.Horizontal
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedModifiers: Qt.KeyboardModifierMask
        onWheel: event => {
            if (event.angleDelta.y === 0)
                wheelTurns.turned(event)
        }
    }

    // Adds what every widget's menu ends with (settings, edit, remove) to a
    // menu; the bar's slot fills it in.
    property var addBarEntries: null
    // A pill's menu is open: the tips go, both stand in the same place.
    property bool menuUp: false
    Component {
        id: menuComponent
        Menu {
            id: menu
            required property var target
            objectName: "workspaceMenu"
            popupType: Popup.Window
            onAboutToShow: root.menuUp = true
            onAboutToHide: root.menuUp = false
            onClosed: destroy(1000)
            Component.onCompleted: if (root.addBarEntries) root.addBarEntries(menu)
            MenuItem {
                text: qsTr("Show")
                enabled: !menu.target.shown
                onTriggered: root.workspaces.switchTo(menu.target.id)
            }
            MenuItem {
                objectName: "overview"
                text: qsTr("Overview of all workspaces")
                onTriggered: overview.openFromMenu(root)
            }
            MenuItem {
                objectName: "moveHere"
                text: qsTr("Move the window in front here")
                readonly property bool shown: root.features.indexOf("moveWindow") >= 0
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                onTriggered: root.workspaces.moveActiveWindow(menu.target.id)
            }
            MenuItem {
                objectName: "rename"
                text: qsTr("Rename…")
                readonly property bool shown: root.features.indexOf("rename") >= 0
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                onTriggered: renameCard.openFor(menu.target)
            }
            MenuSeparator {}
            MenuItem {
                objectName: "newWorkspace"
                text: qsTr("New workspace")
                enabled: root.features.indexOf("create") >= 0
                onTriggered: root.workspaces.create()
            }
        }
    }

    // The overview: every workspace as a tile of the grid (the user's
    // columns, else as square as their number allows), the shown one
    // filled. A click shows one; the arrows move a highlight (grid.js, with
    // wrap-around as set), Enter or Space shows it, Esc closes. Where the
    // backend can send a window, each tile has "Move the window in front
    // here". No window thumbnails: Windows composes nothing for the windows
    // of a desktop that is not shown, and workspaces/1 does not say which
    // windows are on which.
    Popover {
        id: overview
        objectName: "workspaceOverview"
        property int highlight: -1
        readonly property int overviewColumns: Grid.overviewColumns(root.mine.length, root.columns)
        onAboutToShow: highlight = root.currentIndex
        function stepHighlight(direction) {
            const from = highlight >= 0 ? highlight : root.currentIndex
            const to = Grid.neighbour(from, direction, root.mine.length, overviewColumns, root.wrap)
            if (to >= 0)
                highlight = to
        }
        function showHighlight() {
            if (highlight >= 0 && highlight < root.mine.length) {
                root.show(root.mine[highlight])
                close()
            }
        }
        content: Component {
            ColumnLayout {
                id: overviewBody
                objectName: "overviewBody"
                spacing: 8
                activeFocusOnTab: true
                Accessible.role: Accessible.Table
                Accessible.name: qsTr("Overview of all workspaces")
                Accessible.description: overview.highlight >= 0 && overview.highlight < root.mine.length
                                        ? root.spoken(root.mine[overview.highlight]) : ""
                Component.onCompleted: overview.keyboardItem = overviewBody
                Keys.onPressed: event => {
                    switch (event.key) {
                    case Qt.Key_Left: overview.stepHighlight("left"); break
                    case Qt.Key_Right: overview.stepHighlight("right"); break
                    case Qt.Key_Up: overview.stepHighlight("up"); break
                    case Qt.Key_Down: overview.stepHighlight("down"); break
                    case Qt.Key_Return:
                    case Qt.Key_Enter:
                    case Qt.Key_Space: overview.showHighlight(); break
                    default: return
                    }
                    event.accepted = true
                }
                Label {
                    text: root.gridOn ? qsTr("Workspaces, %1 per row").arg(root.columns) : qsTr("Workspaces")
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                    font.bold: true
                    color: Theme.colors.text
                }
                GridLayout {
                    objectName: "overviewGrid"
                    columns: overview.overviewColumns
                    rowSpacing: 8
                    columnSpacing: 8
                    Repeater {
                        model: root.mine.length
                        delegate: Rectangle {
                            id: tile
                            required property int index
                            readonly property var w: root.mine[index] || ({ id: "", name: "", index: 0, shown: false, focused: false, windows: 0, urgent: false })
                            readonly property bool lit: overview.highlight === index
                            objectName: "overviewTile:" + w.id
                            Layout.preferredWidth: Math.round(132 * Theme.textScale)
                            Layout.preferredHeight: Math.round(78 * Theme.textScale)
                            radius: 8
                            color: w.shown ? Qt.alpha(Theme.colors.accent, 0.35)
                                 : tileHover.hovered ? Qt.alpha(Theme.colors.text, 0.10) : Qt.alpha(Theme.colors.text, 0.05)
                            border.width: lit ? 2 : 1
                            border.color: lit ? Theme.colors.accent
                                        : w.urgent ? Theme.colors.error : Qt.alpha(Theme.colors.text, 0.2)
                            Accessible.role: Accessible.Button
                            Accessible.name: root.spoken(w)
                            Accessible.description: w.windows > 0 ? qsTr("%n window(s)", "", w.windows) : ""
                            Accessible.onPressAction: { root.show(w); overview.close() }
                            // Each time the overview opens the tiles come in one
                            // after another, growing a little as they fade in
                            // (Theme.motion: at once with animations off).
                            transform: Scale {
                                id: tileGrow
                                origin.x: tile.width / 2
                                origin.y: tile.height / 2
                            }
                            SequentialAnimation {
                                id: tileIn
                                ScriptAction {
                                    script: {
                                        tile.opacity = Theme.motion.normal > 0 ? 0 : 1
                                        tileGrow.xScale = tileGrow.yScale = Theme.motion.normal > 0 ? 0.92 : 1
                                    }
                                }
                                PauseAnimation { duration: Math.min(tile.index, 8) * Math.round(Theme.motion.fast / 6) }
                                ParallelAnimation {
                                    NumberAnimation { target: tile; property: "opacity"; to: 1; duration: Theme.motion.normal }
                                    NumberAnimation {
                                        target: tileGrow
                                        properties: "xScale,yScale"
                                        to: 1
                                        duration: Theme.motion.normal
                                        easing.type: Easing.OutCubic
                                    }
                                }
                            }
                            Component.onCompleted: tileIn.restart()
                            Connections {
                                target: overview
                                function onAboutToShow() { tileIn.restart() }
                            }
                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: tile.w.name ? tile.w.name : qsTr("Workspace %1").arg(tile.w.index)
                                    elide: Text.ElideRight
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(12 * Theme.textScale)
                                    font.bold: tile.w.focused
                                    color: tile.w.urgent ? Theme.colors.error : Theme.colors.text
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: tile.w.windows >= 0
                                    text: tile.w.windows === 0 ? qsTr("Empty") : qsTr("%n window(s)", "", tile.w.windows)
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(11 * Theme.textScale)
                                    color: Qt.alpha(Theme.colors.text, 0.7)
                                }
                                Item { Layout.fillHeight: true }
                                Button {
                                    objectName: "overviewMoveHere"
                                    visible: root.features.indexOf("moveWindow") >= 0 && !tile.w.shown
                                    // Short: a tile is 132 px wide; the whole of it in the tip.
                                    text: qsTr("Move here")
                                    Accessible.name: qsTr("Move the window in front to %1").arg(root.label(tile.w))
                                    ToolTip.visible: hovered
                                    ToolTip.delay: 500
                                    ToolTip.text: Accessible.name
                                    font.pixelSize: Math.round(10 * Theme.textScale)
                                    Layout.fillWidth: true
                                    focusPolicy: Qt.NoFocus
                                    onClicked: root.workspaces.moveActiveWindow(tile.w.id)
                                }
                            }
                            HoverHandler { id: tileHover }
                            TapHandler {
                                onTapped: { root.show(tile.w); overview.close() }
                            }
                        }
                    }
                }
            }
        }
    }

    Popover {
        id: renameCard
        objectName: "renameCard"
        property string targetId
        function openFor(w) {
            targetId = w.id
            nameField.text = w.name
            openFromMenu(root)
        }
        onOpened: {
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
        card: RowLayout {
            spacing: 8
            TextField {
                id: nameField
                objectName: "nameField"
                placeholderText: qsTr("Name")
                Layout.preferredWidth: 180
                onAccepted: { root.workspaces.rename(renameCard.targetId, text); renameCard.close() }
            }
            Button {
                text: qsTr("Rename")
                enabled: nameField.text.trim() !== ""
                onClicked: { root.workspaces.rename(renameCard.targetId, nameField.text); renameCard.close() }
            }
        }
    }
}
