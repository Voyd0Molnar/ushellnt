// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// A light task manager over processes/1: every process with CPU and memory,
// sortable columns, a filter, grouping by program. The list is sampled only
// while this window is open (the interest belongs to this item).
//
// Keys: Up/Down select, Delete ends, Shift+Delete kills, Ctrl+F filter,
// Ctrl+G group, Esc clears the filter or closes.
Rectangle {
    id: root

    property string pluginId
    property var settings: ({})

    readonly property var procs: Services.get("processes", 1, ["list"], root)
    readonly property var stats: Services.get("sysstats", 1, ["cpu", "memory"], root)
    readonly property bool ready: procs !== null && procs.available
    // A row (and the header) grows with the text: 26 at the theme's size,
    // taller under Windows' Accessibility > Text size.
    readonly property int rowHeight: Math.max(26, Math.round(12 * Theme.textScale) + 14)

    property string sortKey: "cpu"
    property bool sortDown: true
    property bool grouped: false
    property string selectedKey: ""
    // Up and Down choose a process on the panel itself: Narrator is told
    // which one (its name, number, processor and memory).
    onSelectedKeyChanged: {
        const r = selectedRow()
        if (r && root.activeFocus && typeof root.Accessible.announce === "function")
            root.Accessible.announce(qsTr("%1, process %2, processor %3, memory %4")
                                .arg(r.name).arg(r.pid).arg(percent(r.cpu)).arg(bytes(r.memory)))
    }
    property string message: ""
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: if (message !== "") Accessible.announce(message)

    readonly property var columns: [
        { key: "name", title: qsTr("Name"), width: -1 },
        { key: "pid", title: grouped ? qsTr("Count") : qsTr("PID"), width: 70 },
        { key: "cpu", title: qsTr("CPU"), width: 76 },
        { key: "memory", title: qsTr("Memory"), width: 96 },
        { key: "threads", title: qsTr("Threads"), width: 70 },
        { key: "user", title: qsTr("User"), width: 130 }
    ]

    color: Theme.colors.background
    focus: true

    function bytes(n) {
        if (n < 0 || n === undefined) return "–"
        if (n >= 1073741824) return (n / 1073741824).toFixed(2) + " GB"
        if (n >= 1048576) return (n / 1048576).toFixed(1) + " MB"
        return Math.round(n / 1024) + " kB"
    }
    function percent(x) { return x < 0 || x === undefined ? "–" : (x * 100).toFixed(1) + " %" }

    // Plain rows from the replica's model, filtered, grouped, sorted, then
    // copied into `table` in place (keeps the scroll position and selection).
    function refresh() {
        const f = filterField.text.trim().toLowerCase()
        let list = []
        const all = ready && root.procs.processes ? root.procs.processes : []
        for (let i = 0; i < all.length; ++i) {
            const p = all[i]
            if (!p || p.pid === undefined) continue
            if (f && p.name.toLowerCase().indexOf(f) < 0 && String(p.pid).indexOf(f) !== 0
                    && (p.user || "").toLowerCase().indexOf(f) < 0)
                continue
            list.push({ key: String(p.pid), name: p.name, pid: Number(p.pid), pids: String(p.pid), count: 1,
                        cpu: p.cpu, memory: Number(p.memory), threads: p.threads, user: p.user || "",
                        elevated: p.elevated === true, path: p.path || "" })
        }
        if (grouped) {
            const byName = {}
            const groups = []
            for (const r of list) {
                let g = byName[r.name]
                if (!g) {
                    g = byName[r.name] = { key: "name:" + r.name, name: r.name, pid: 0, pids: "", count: 0,
                                           cpu: 0, memory: 0, threads: 0, user: r.user, elevated: false, path: r.path }
                    groups.push(g)
                }
                g.pids += (g.count ? "," : "") + r.pid
                g.count++
                g.cpu += Math.max(0, r.cpu)
                g.memory += Math.max(0, r.memory)
                g.threads += r.threads
                g.elevated = g.elevated || r.elevated
                if (g.user !== r.user) g.user = "…"
            }
            for (const g of groups) g.pid = g.count
            list = groups
        }
        const k = sortKey, dir = sortDown ? -1 : 1
        list.sort((a, b) => {
            const x = a[k], y = b[k]
            if (typeof x === "string") return dir * x.localeCompare(y) || a.pid - b.pid
            return dir * ((x === undefined ? -1 : x) - (y === undefined ? -1 : y)) || a.name.localeCompare(b.name)
        })
        for (let i = 0; i < list.length; ++i) {
            if (i < table.count) table.set(i, list[i])
            else table.append(list[i])
        }
        if (table.count > list.length) table.remove(list.length, table.count - list.length)
    }

    function selectedRow() {
        for (let i = 0; i < table.count; ++i)
            if (table.get(i).key === selectedKey) return table.get(i)
        return null
    }
    function selectedIndex() {
        for (let i = 0; i < table.count; ++i)
            if (table.get(i).key === selectedKey) return i
        return -1
    }
    function move(delta) {
        if (table.count === 0) return
        const i = Math.max(0, Math.min(table.count - 1, selectedIndex() + delta))
        selectedKey = table.get(i).key
        view.positionViewAtIndex(i, ListView.Contain)
    }
    function each(action) {
        const r = selectedRow()
        if (!r || !ready) return
        for (const pid of r.pids.split(",")) action(Number(pid))
    }
    function endSelected() { each(pid => procs.end(pid)) }
    function killSelected() { each(pid => procs.kill(pid)) }
    function priority(level) { each(pid => procs.setPriority(pid, level)) }
    function sortBy(key) {
        if (sortKey === key) sortDown = !sortDown
        else { sortKey = key; sortDown = key !== "name" && key !== "user" }
        refresh()
    }

    ListModel { id: table }

    // A new list arrives every interval.
    Connections {
        target: root.procs
        function onProcessesChanged() { root.refresh() }
    }

    Connections {
        target: root.procs
        function onFailed(pid, action, reason) {
            // processes/1's reason is a plain string: Windows' own error text
            // (already in the user's language) or one of the provider's
            // known English texts, recognised here.
            const actions = { end: qsTr("End"), kill: qsTr("Kill"), priority: qsTr("Priority"), reveal: qsTr("Open file location") }
            root.message = qsTr("%1 %2: %3").arg(actions[action] || action).arg(pid).arg(Shell.providerTextOf(reason, "processes"))
        }
    }

    Shortcut { sequence: "Ctrl+F"; onActivated: filterField.forceActiveFocus() }
    Shortcut { sequence: "Ctrl+G"; onActivated: { root.grouped = !root.grouped; root.refresh() } }
    Shortcut { sequence: "Delete"; enabled: !filterField.activeFocus; onActivated: root.endSelected() }
    Shortcut { sequence: "Shift+Delete"; enabled: !filterField.activeFocus; onActivated: root.killSelected() }
    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (filterField.text !== "") { filterField.text = ""; root.forceActiveFocus() }
            else Shell.closePanel(root.pluginId)
        }
    }
    Keys.onUpPressed: move(-1)
    Keys.onDownPressed: move(1)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_PageDown) { move(Math.floor(view.height / 26)); event.accepted = true }
        else if (event.key === Qt.Key_PageUp) { move(-Math.floor(view.height / 26)); event.accepted = true }
        else if ((event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))
                 && selectedRow()) {
            // The chosen process's menu at its row, not at the pointer.
            view.positionViewAtIndex(selectedIndex(), ListView.Contain)
            const item = view.itemAtIndex(selectedIndex())
            if (item)
                rowMenu.popup(item, 24, item.height)
            else
                rowMenu.popup(view, 24, 24)
            event.accepted = true
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8

        // Machine load and the filter.
        RowLayout {
            Layout.fillWidth: true
            spacing: 16
            Stat {
                label: qsTr("CPU")
                value: root.stats && root.stats.available && root.stats.cpuLoad >= 0
                       ? Math.round(root.stats.cpuLoad * 100) + " %" : "–"
                fraction: root.stats && root.stats.available ? root.stats.cpuLoad : 0
            }
            Stat {
                label: qsTr("Memory")
                value: root.stats && root.stats.available && root.stats.memoryTotal > 0
                       ? root.bytes(root.stats.memoryUsed) + " / " + root.bytes(root.stats.memoryTotal) : "–"
                fraction: root.stats && root.stats.available && root.stats.memoryTotal > 0
                          ? root.stats.memoryUsed / root.stats.memoryTotal : 0
            }
            Text {
                text: root.ready ? qsTr("%n process(es)", "", root.procs.count) : qsTr("waiting for the processes service…")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            // The filter gives way first: the row is never wider than the
            // window, which would push the table and End / Kill out of it.
            Item { Layout.fillWidth: true }
            CheckBox {
                text: qsTr("Group by program")
                checked: root.grouped
                onToggled: { root.grouped = checked; root.refresh() }
            }
            TextField {
                id: filterField
                objectName: "filter"
                placeholderText: qsTr("Filter (Ctrl+F)")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                Layout.minimumWidth: 80
                Layout.preferredWidth: 200
                Layout.maximumWidth: 200
                onTextChanged: root.refresh()
                Keys.onDownPressed: { root.forceActiveFocus(); root.move(1) }
                Keys.onReturnPressed: root.forceActiveFocus()
            }
        }

        // Header: click to sort.
        Row {
            id: header
            Layout.fillWidth: true
            height: root.rowHeight
            Repeater {
                model: root.columns
                delegate: Rectangle {
                    required property var modelData
                    width: modelData.width > 0 ? modelData.width : header.width - root.fixedWidth()
                    height: header.height
                    color: hoverHead.hovered ? Qt.alpha(Theme.colors.accent, 0.12) : "transparent"
                    // A column header to sort by, from the keyboard too.
                    activeFocusOnTab: true
                    Accessible.role: Accessible.ColumnHeader
                    Accessible.name: modelData.title
                    Accessible.description: root.sortKey === modelData.key
                                            ? (root.sortDown ? qsTr("Sorted, largest first") : qsTr("Sorted, smallest first"))
                                            : qsTr("Sort by this column")
                    Accessible.onPressAction: root.sortBy(modelData.key)
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                            root.sortBy(modelData.key)
                            event.accepted = true
                        }
                    }
                    FocusRing { radius: 2 }
                    radius: 4
                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        verticalAlignment: Text.AlignVCenter
                        horizontalAlignment: modelData.key === "name" || modelData.key === "user" ? Text.AlignLeft : Text.AlignRight
                        text: modelData.title + (root.sortKey === modelData.key ? (root.sortDown ? " ▾" : " ▴") : "")
                        color: root.sortKey === modelData.key ? Theme.colors.text : Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    HoverHandler { id: hoverHead }
                    TapHandler { onTapped: root.sortBy(modelData.key) }
                }
            }
        }

        ListView {
            id: view
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: table
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int index
                required property string key
                required property string name
                required property real pid
                required property string pids
                required property real cpu
                required property real memory
                required property real threads
                required property string user
                required property bool elevated
                readonly property bool selected: key === root.selectedKey
                // Chosen with Up and Down on the panel; Delete ends it,
                // Shift+Delete kills it, the menu key opens its menu.
                Accessible.role: Accessible.Row
                Accessible.name: (elevated ? qsTr("administrator") + ", " : "") + name
                Accessible.description: qsTr("process %1, processor %2, memory %3").arg(pid).arg(root.percent(cpu)).arg(root.bytes(memory))
                Accessible.selected: selected
                Accessible.onPressAction: { root.selectedKey = key; root.forceActiveFocus() }
                width: view.width
                height: root.rowHeight
                radius: 4
                color: selected ? Qt.alpha(Theme.colors.accent, 0.28)
                     : index % 2 ? Qt.alpha(Theme.colors.text, 0.035) : "transparent"

                Row {
                    anchors.fill: parent
                    Cell { width: header.width - root.fixedWidth(); text: (row.elevated ? "🛡 " : "") + row.name; leftAligned: true }
                    Cell { width: 70; text: String(row.pid) }
                    Cell {
                        width: 76
                        text: root.percent(row.cpu)
                        heat: row.cpu
                    }
                    Cell { width: 96; text: root.bytes(row.memory) }
                    Cell { width: 70; text: String(row.threads) }
                    Cell { width: 130; text: row.user; leftAligned: true }
                }
                TapHandler {
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onTapped: (point, button) => {
                        root.selectedKey = row.key
                        root.forceActiveFocus()
                        if (button === Qt.RightButton)
                            rowMenu.popup()
                    }
                    onDoubleTapped: root.each(pid => root.procs.reveal(pid))
                }
            }
        }

        // Status: what failed, and the keys.
        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: root.message !== "" ? root.message
                     : qsTr("Delete: end   Shift+Delete: kill   right click: priority, file location   Ctrl+G: group")
                color: root.message !== "" ? Theme.colors.error : Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.textScale)
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Button { text: qsTr("End"); enabled: root.selectedKey !== ""; onClicked: root.endSelected() }
            Button { text: qsTr("Kill"); enabled: root.selectedKey !== ""; onClicked: root.killSelected() }
        }
    }

    function fixedWidth() {
        let w = 0
        for (const c of columns) if (c.width > 0) w += c.width
        return w
    }

    Menu {
        id: rowMenu
        // Closed: the keyboard is on the list again (Up, Down, Delete).
        onClosed: root.forceActiveFocus()
        MenuItem { text: qsTr("End"); onTriggered: root.endSelected() }
        MenuItem { text: qsTr("Kill now"); onTriggered: root.killSelected() }
        MenuSeparator {}
        Menu {
            title: qsTr("Priority")
            MenuItem { text: qsTr("High"); onTriggered: root.priority(2) }
            MenuItem { text: qsTr("Above normal"); onTriggered: root.priority(1) }
            MenuItem { text: qsTr("Normal"); onTriggered: root.priority(0) }
            MenuItem { text: qsTr("Below normal"); onTriggered: root.priority(-1) }
            MenuItem { text: qsTr("Low"); onTriggered: root.priority(-2) }
        }
        MenuItem { text: qsTr("Open file location"); onTriggered: root.each(pid => root.procs.reveal(pid)) }
    }

    component Cell: Text {
        property bool leftAligned: false
        property real heat: -1
        height: parent ? parent.height : root.rowHeight
        leftPadding: 8
        rightPadding: 8
        verticalAlignment: Text.AlignVCenter
        horizontalAlignment: leftAligned ? Text.AlignLeft : Text.AlignRight
        elide: Text.ElideRight
        color: Theme.colors.text
        font.family: leftAligned ? Theme.fonts.ui : Theme.fonts.mono
        font.pixelSize: Math.round(12 * Theme.textScale)
        Rectangle { // busy processes glow
            anchors.fill: parent
            z: -1
            visible: parent.heat > 0.01
            color: Qt.alpha(Theme.colors.accent, Math.min(0.45, parent.heat * 2))
        }
    }

    component Stat: ColumnLayout {
        property string label
        property string value
        property real fraction: 0
        spacing: 3
        RowLayout {
            spacing: 6
            Text { text: parent.parent.label; color: Theme.colors.textSecondary; font.family: Theme.fonts.ui; font.pixelSize: Math.round(11 * Theme.textScale); font.weight: Font.DemiBold }
            Text { text: parent.parent.value; color: Theme.colors.text; font.family: Theme.fonts.ui; font.pixelSize: Math.round(13 * Theme.textScale); font.weight: Font.DemiBold }
        }
        Rectangle {
            Layout.preferredWidth: 140
            height: 4
            radius: 2
            color: Qt.alpha(Theme.colors.text, 0.12)
            Rectangle {
                width: parent.width * Math.max(0, Math.min(1, parent.parent.fraction))
                height: parent.height
                radius: 2
                color: Theme.colors.accent
            }
        }
    }
}
