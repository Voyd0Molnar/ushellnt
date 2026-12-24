// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// A command's output as a widget, again every "interval" seconds; a click
// runs "onClick" and then the command again. The command runs in the
// platform's shell (PowerShell on Windows, sh elsewhere) through the core's
// Command, which needs this plugin's `processes` permission and logs every
// run. A run never overlaps the last one and is stopped after 30 s.
//
// format "text": the first line of the output, the rest in the tooltip.
// format "json": one line as Waybar has it -
//   {"text": "42%", "tooltip": "CPU load", "class": "warning", "percentage": 42}
// "class" warning / critical colours the text; "percentage" draws a bar.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property string command: String(settings.command || "")
    readonly property bool json: settings.format === "json"

    property string text: command ? "…" : qsTr("No command")
    property string tip: command
    property string cls: ""
    property real percentage: -1
    property bool failed: false

    property int runId: 0
    property var lines: []

    function refresh() {
        if (!command || runId > 0)
            return
        lines = []
        runId = cmd.runScript(command)
        if (runId === 0) {
            failed = true
            text = "!"
            tip = qsTr("Cannot run: %1").arg(command)
            return
        }
        watchdog.restart()
    }
    function show(exitCode) {
        const out = lines.join("\n").trim()
        failed = exitCode !== 0
        if (json && !failed) {
            try {
                const o = JSON.parse(lines.find(l => l.trim().startsWith("{")) || "{}")
                text = o.text !== undefined ? String(o.text) : ""
                tip = o.tooltip !== undefined ? String(o.tooltip) : command
                cls = o.class !== undefined ? String(o.class) : ""
                percentage = typeof o.percentage === "number" ? Math.max(0, Math.min(100, o.percentage)) : -1
                return
            } catch (e) {
                failed = true
            }
        }
        const first = out.split("\n")[0] || ""
        text = failed ? "!" : first
        tip = failed ? qsTr("%1 failed (%2):\n%3").arg(command).arg(exitCode).arg(out.slice(0, 600))
                     : (out.indexOf("\n") >= 0 ? out.slice(first.length + 1) : command)
        cls = ""
        percentage = -1
    }

    Command {
        id: cmd
        onOutput: (id, line) => {
            // The first lines are what the widget shows (and its tip): a
            // command that floods its output until the watchdog stops it
            // keeps no more than these.
            if (id === root.runId && root.lines.length < 1000)
                root.lines.push(line)
            else if (id === root.clickId && line.length > 0)
                console.log("script widget, on click:", line)
        }
        onFinished: (id, exitCode) => {
            if (id === root.runId) {
                watchdog.stop()
                root.runId = 0
                root.show(exitCode)
            } else if (id === root.clickId) {
                root.clickId = 0
                root.refresh()
            }
        }
    }
    property int clickId: 0
    // A command that hangs is stopped: the widget must not wait for ever.
    Timer {
        id: watchdog
        interval: 30000
        onTriggered: {
            if (root.runId > 0)
                cmd.stop(root.runId)
        }
    }
    // The user's interval, doubled on battery; none while nobody sees the
    // bar - triggeredOnStart runs it once at once when they are back
    // (docs/power.md).
    Timer {
        objectName: "scriptRefresh"
        interval: Math.max(1, Number(root.settings.interval) || 60) * 1000 * (Shell.powerSaving ? 2 : 1)
        running: root.command.length > 0 && !Shell.unseen
        repeat: true
        triggeredOnStart: true
        onTriggered: root.refresh()
    }
    onCommandChanged: Qt.callLater(refresh)

    implicitWidth: Math.max(label.implicitWidth + 12, 24)
    implicitHeight: label.implicitHeight + (bar.visible ? 6 : 0)

    Text {
        id: label
        objectName: "scriptText"
        anchors.centerIn: parent
        anchors.verticalCenterOffset: bar.visible ? -3 : 0
        text: root.text
        width: Math.min(implicitWidth, root.compact ? 220 : 180)
        elide: Text.ElideRight
        color: root.failed || root.cls === "critical" ? Theme.colors.error
             : root.cls === "warning" ? Theme.colors.warning
             : Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round((root.compact ? 12 : 13) * Theme.barTextScale)
        font.weight: root.cls ? Font.DemiBold : Font.Normal
    }
    Rectangle {
        id: bar
        visible: root.percentage >= 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        width: Math.max(24, label.width)
        height: 3
        radius: 1.5
        color: Theme.colors.highlight
        Rectangle {
            width: parent.width * root.percentage / 100
            height: parent.height
            radius: 1.5
            color: label.color === Theme.colors.text ? Theme.colors.accent : label.color
        }
    }

    // A click, or Enter / Space on its tile: the click command, else a refresh.
    function keyboardActivate(tile) {
        const click = String(root.settings.onClick || "")
        if (click && root.clickId === 0)
            root.clickId = cmd.runScript(click)
        else
            root.refresh()
    }
    TapHandler { onTapped: root.keyboardActivate(null) }
    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && root.tip.length > 0
        text: root.tip
    }
}
