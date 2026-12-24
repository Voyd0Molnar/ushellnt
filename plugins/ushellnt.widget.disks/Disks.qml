// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// Free space on the system drive, or every drive (sysstats/1, group
// "disks"). A click opens the drive. Settings: mountPoint (empty: the
// system drive), allDrives.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false

    readonly property var stats: Services.get("sysstats", 1, ["disks"])
    readonly property bool ready: stats !== null && stats.available
    readonly property bool windows: Qt.platform.os === "windows"
    readonly property string target: settings.mountPoint ? settings.mountPoint : windows ? "C:/" : "/"
    // Touch (docs/touch.md): a finger held on a drive shows its tooltip -
    // the free space hovering gives; the slot leaves the holds to it.
    readonly property bool handlesTouchHold: true

    function bytes(n) {
        if (n >= 1099511627776) return (n / 1099511627776).toFixed(1) + " TB"
        if (n >= 1073741824) return Math.round(n / 1073741824) + " GB"
        return Math.round(n / 1048576) + " MB"
    }
    // "C:" on Windows; on Linux "/" or the last folder ("home").
    function shortName(mount) {
        if (!mount) // the row's data has not come yet
            return ""
        if (windows)
            return mount.replace(/[\\/]+$/, "")
        return mount === "/" ? "/" : mount.replace(/\/+$/, "").split("/").pop()
    }

    // Said on its tile by Narrator: the free room of each drive shown.
    readonly property string accessibleDescription: {
        const out = []
        for (let i = 0; i < drives.count; ++i) {
            const d = drives.itemAt(i)
            if (d && d.visible)
                out.push(d.Accessible.name)
        }
        return out.join("; ")
    }
    function open(mount) { Qt.openUrlExternally((windows ? "file:///" : "file://") + mount) }
    // The drive at p; without p, or between two, the first one shown.
    function driveAt(p) {
        let first = null
        for (let i = 0; i < drives.count; ++i) {
            const d = drives.itemAt(i)
            if (!d || !d.visible)
                continue
            if (p && d.contains(d.mapFromItem(root, p.x, p.y)))
                return d
            first = first || d
        }
        return first
    }
    // Enter or Space on its tile: the drive it shows (the first, with all).
    function keyboardActivate(tile) {
        const d = driveAt(null)
        if (d)
            open(d.mountPoint)
    }
    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        const d = driveAt(p)
        const mount = d ? d.mountPoint : ""
        return mount === "" ? [] : [{ text: qsTr("Open drive %1").arg(shortName(mount)), run: () => root.open(mount) }]
    }

    implicitWidth: Math.max(grid.implicitWidth, 24) + 8
    implicitHeight: Math.max(grid.implicitHeight, 24)

    Text {
        anchors.centerIn: parent
        visible: grid.implicitWidth === 0 // no drive shown (yet)
        text: root.shortName(root.target) + " -"
        color: Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(11 * Theme.barTextScale)
    }

    Grid {
        id: grid
        anchors.centerIn: parent
        columns: root.vertical ? 1 : -1
        rows: root.vertical ? -1 : 1
        spacing: Theme.metrics.spacing

        Repeater {
            id: drives
            model: root.ready ? root.stats.disks : null
            delegate: Column {
                id: drive
                required property var mountPoint
                required property var label
                required property var used
                required property var total
                readonly property bool known: mountPoint !== undefined && total > 0
                readonly property real fraction: known ? used / total : 0
                readonly property bool full: fraction > 0.9
                objectName: "disk:" + mountPoint
                visible: known && (root.settings.allDrives === true || mountPoint === root.target)
                spacing: 3
                // Full is said in words too, not only in red.
                Accessible.role: Accessible.Button
                Accessible.name: (known ? qsTr("Drive %1: %2 free of %3").arg(root.shortName(mountPoint))
                                          .arg(root.bytes(total - used)).arg(root.bytes(total)) : "")
                                 + (full ? ", " + qsTr("almost full") : "")
                Accessible.onPressAction: root.open(mountPoint)

                Row {
                    spacing: 4
                    Text {
                        text: drive.known ? root.shortName(drive.mountPoint) : ""
                        color: Theme.colors.textSecondary
                        font.pixelSize: Math.round(10 * Theme.barTextScale)
                        font.family: Theme.fonts.ui
                        font.weight: Font.DemiBold
                    }
                    Text { // almost full: a mark as well as the red
                        objectName: "fullMark"
                        visible: drive.full
                        text: "!"
                        color: Theme.colors.error
                        font.pixelSize: Math.round(12 * Theme.barTextScale)
                        font.family: Theme.fonts.ui
                        font.weight: Font.Bold
                        Accessible.ignored: true
                    }
                    Text {
                        objectName: "free"
                        text: drive.known ? root.bytes(drive.total - drive.used) : "-"
                        color: drive.full ? Theme.colors.error : Theme.colors.text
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
                    Rectangle {
                        width: Math.max(parent.height, parent.width * drive.fraction)
                        height: parent.height
                        radius: parent.radius
                        color: drive.full ? Theme.colors.error : Theme.colors.accent
                    }
                }

                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    onTapped: root.open(drive.mountPoint)
                }
                TouchHold {
                    objectName: "driveHold"
                    onHeld: touchTip.restart()
                }
                Timer { id: touchTip; interval: 4000 }
                BarTip {
                    objectName: "driveTip"
                    visible: hover.hovered || touchTip.running
                    text: (drive.label && drive.label !== drive.mountPoint ? drive.label + " (" + root.shortName(drive.mountPoint) + ")"
                                                                           : root.shortName(drive.mountPoint))
                          + "\n" + qsTr("%1 free of %2").arg(root.bytes(drive.total - drive.used)).arg(root.bytes(drive.total))
                }
            }
        }
    }
}
