// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import UShellNT.Theme

// CPU and memory as two small bars, from the sysstats/1 service. Shows "-"
// while the provider is not available. A click opens the task manager.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false

    readonly property var stats: Services.get("sysstats", 1,
        root.settings.showNetwork ? ["cpu", "memory", "network"] : ["cpu", "memory"])
    readonly property bool ready: stats && stats.available
    readonly property real cpu: ready ? stats.cpuLoad : -1
    readonly property real memory: ready && stats.memoryTotal > 0 ? stats.memoryUsed / stats.memoryTotal : -1

    implicitWidth: grid.implicitWidth + 8
    implicitHeight: grid.implicitHeight

    function rate(bytes) {
        if (bytes >= 1048576) return qsTr("%1 MB/s").arg((bytes / 1048576).toFixed(1))
        if (bytes >= 1024) return qsTr("%1 kB/s").arg(Math.round(bytes / 1024))
        return qsTr("%1 B/s").arg(bytes)
    }

    // A click opens the task manager.
    TapHandler { onTapped: Shell.openPanel("ushellnt.panel.tasks", root) }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    // Enter or Space with the keyboard on its tile (WidgetSlot): the same.
    // The task manager has the keyboard; Esc closes it and the bar has the
    // keyboard again, on this tile.
    function keyboardActivate(tile) { Shell.openPanel("ushellnt.panel.tasks", root) }
    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        return [{ text: qsTr("Task manager"), run: () => Shell.openPanel("ushellnt.panel.tasks", root) }]
    }

    // What a screen reader says on the tile: the numbers, not just a name.
    function percent(v) { return v < 0 ? "-" : Math.round(v * 100) + "%" }
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("CPU %1, RAM %2").arg(percent(cpu)).arg(percent(memory))
                     + (root.settings.showNetwork === true && root.ready
                        ? ", " + qsTr("down %1, up %2").arg(rate(root.stats.netRxRate)).arg(rate(root.stats.netTxRate)) : "")
    Accessible.description: qsTr("Opens the task manager")

    Grid {
        id: grid
        anchors.centerIn: parent
        columns: root.vertical ? 1 : (root.settings.showNetwork ? 3 : 2)
        spacing: Theme.metrics.spacing

        Meter { label: qsTr("CPU"); value: root.cpu }
        Meter { label: qsTr("RAM"); value: root.memory }
        Column {
            visible: root.settings.showNetwork === true
            Text {
                text: "↓ " + (root.ready ? root.rate(root.stats.netRxRate) : "-")
                color: Theme.colors.text; font.pixelSize: Math.round(11 * Theme.barTextScale); font.family: Theme.fonts.ui
            }
            Text {
                text: "↑ " + (root.ready ? root.rate(root.stats.netTxRate) : "-")
                color: Theme.colors.textSecondary; font.pixelSize: Math.round(11 * Theme.barTextScale); font.family: Theme.fonts.ui
            }
        }
    }

    component Meter: Column {
        property string label
        property real value: -1 // 0..1, or -1 for unknown
        spacing: 3

        Row {
            spacing: 4
            Text {
                text: parent.parent.label
                color: Theme.colors.textSecondary
                font.pixelSize: Math.round(10 * Theme.barTextScale)
                font.family: Theme.fonts.ui
                font.weight: Font.DemiBold
            }
            Text {
                text: parent.parent.value < 0 ? "-" : Math.round(parent.parent.value * 100) + "%"
                color: Theme.colors.text
                font.pixelSize: Math.round(12 * Theme.barTextScale)
                font.family: Theme.fonts.ui
                font.weight: Font.DemiBold
            }
        }
        Rectangle {
            width: 44
            height: 4
            radius: 2
            color: Theme.colors.highlight
            opacity: 0.9
            Rectangle {
                width: Math.max(parent.height, parent.width * Math.max(0, parent.parent.value))
                height: parent.height
                radius: parent.radius
                visible: parent.parent.value >= 0
                color: parent.parent.value > 0.85 ? Theme.colors.error : Theme.colors.accent
                // No Behavior on width: the reading changes with every poll,
                // so an eased bar would animate on its own at rest (tst_idle).
            }
        }
    }
}
