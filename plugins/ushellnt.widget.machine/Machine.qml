// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// This machine (machine/1): its name on the bar, with an environment tag in
// front - "PROD" in red on a production server - and a dot when a restart
// is waiting. A click shows the rest (user, domain, addresses, system,
// uptime, a remote session; with machine/1.1 also when the user signed in,
// gateways, DNS servers, the model and why a restart waits; with 1.2 the
// sign-in before this one) with a button that copies it all, for the help
// desk on the phone. While a tag matches, the bars take a light tint of its
// colour (Theme.environmentColor).
//
// Settings:
//   show  "both" (tag and name), "name", "tag" (only the tag; no room
//         without one)
//   tags  rules, the first that matches wins: "pattern=LABEL colour; ...".
//         The pattern is the computer's name with * and ? ("SRV-PROD-*"),
//         or "remote" for a remote session; the colour a name or #rrggbb
//         (red when left out). "SRV-PROD-*=PROD #d70015; remote=REMOTE orange"
//   tintBars  false: the tag stays on this widget, the bars keep their glass
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var machine: Services.get("machine", 1)
    readonly property bool ready: machine !== null && machine.available
    readonly property string hostName: ready ? machine.hostName : ""
    readonly property string show: ["both", "name", "tag"].indexOf(settings.show) >= 0 ? settings.show : "both"
    readonly property bool tintBars: settings.tintBars !== false

    // Text on the tag: black on a light colour the user picked (yellow,
    // lime), white on a dark one. The colour property reads the name (a
    // Qt.color() call may not exist on Qt 6.8, the Windows build's Qt).
    readonly property color tagColor: tag ? tag.color : "black"
    readonly property color tagInk: (0.2126 * tagColor.r + 0.7152 * tagColor.g + 0.0722 * tagColor.b) > 0.6 ? "black" : "white"
    // The first rule that matches: { label, color } or null.
    readonly property var tag: {
        if (!ready)
            return null
        for (const part of String(settings.tags || "").split(";")) {
            const eq = part.indexOf("=")
            if (eq < 0)
                continue
            const pattern = part.slice(0, eq).trim()
            const words = part.slice(eq + 1).trim().split(/\s+/)
            if (pattern === "" || words[0] === "")
                continue
            const matches = pattern.toLowerCase() === "remote"
                ? machine.remoteSession
                : new RegExp("^" + pattern.replace(/[.+^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*").replace(/\?/g, ".") + "$", "i")
                      .test(hostName)
            if (matches)
                return { label: words[0], color: words[1] || Theme.colors.error }
        }
        return null
    }

    // Uptime, rounded down to minutes; ticks every minute while it can be
    // seen, and reads the time at once on waking (a timer that slept shows
    // the old minute).
    property real now: Date.now()
    Timer {
        interval: 60000; running: root.ready && !Shell.unseen; repeat: true
        onTriggered: root.now = Date.now()
        onRunningChanged: if (running) root.now = Date.now()
    }
    Connections {
        target: Shell
        function onWoke() { root.now = Date.now() }
    }
    function uptime() {
        if (!ready || machine.bootTime <= 0)
            return ""
        const minutes = Math.max(0, Math.floor((now - machine.bootTime) / 60000))
        const d = Math.floor(minutes / 1440), h = Math.floor(minutes % 1440 / 60), m = minutes % 60
        return d > 0 ? qsTr("%1 d %2 h").arg(d).arg(h) : h > 0 ? qsTr("%1 h %2 min").arg(h).arg(m) : qsTr("%1 min").arg(m)
    }

    function when(ms) {
        return new Date(ms).toLocaleString(Qt.locale(), Locale.ShortFormat)
    }
    // A 1.1 list, or [] from a 1.0 provider (undefined there).
    function list(value) {
        return value ? Array.from(value) : []
    }

    // The card's rows, also what "Copy" copies: [label, value].
    readonly property var facts: {
        if (!ready)
            return []
        const rows = [[qsTr("Computer"), hostName], [qsTr("User"), machine.userName]]
        if (machine.domain !== "")
            rows.push([machine.domainJoined ? qsTr("Domain") : qsTr("Workgroup"), machine.domain])
        rows.push([qsTr("Addresses"), (machine.addresses || []).join("\n") || "–"])
        rows.push([qsTr("System"), machine.osName])
        if (machine.bootTime > 0)
            rows.push([qsTr("Up for"), uptime() + "  (" + qsTr("since %1").arg(when(machine.bootTime)) + ")"])
        if (machine.logonTime > 0)
            rows.push([qsTr("Signed in"), when(machine.logonTime)])
        if (machine.lastLogonTime > 0)
            rows.push([qsTr("Last sign-in"), when(machine.lastLogonTime)
                       + (machine.lastLogonFrom ? "  " + qsTr("from %1").arg(machine.lastLogonFrom) : "")])
        const gateways = list(machine.gateways), dns = list(machine.dnsServers)
        if (gateways.length > 0)
            rows.push([gateways.length > 1 ? qsTr("Gateways") : qsTr("Gateway"), gateways.join("\n")])
        if (dns.length > 0)
            rows.push([qsTr("DNS"), dns.join("\n")])
        if (machine.model)
            rows.push([qsTr("Model"), machine.model])
        if (machine.remoteSession)
            rows.push([qsTr("Session"), qsTr("remote")])
        const reasons = root.reasons
        if (machine.rebootPending && reasons.length > 0)
            rows.push([qsTr("Restart for"), reasons.join("\n")])
        if (machine.rebootPending)
            rows.push([qsTr("Restart"), qsTr("waiting - an update needs it")])
        return rows
    }
    // machine/1's rebootReasons is a string list: its known English texts in our language.
    readonly property var reasons: ready ? list(machine.rebootReasons).map(r => Shell.providerTextOf(r, "machine")) : []
    readonly property string summary: facts.map(r => r[0] + ": " + r[1].split("\n").join(", ")).join("\n")
    readonly property string tip: (tag ? tag.label + "  ·  " : "") + hostName
                                  + (ready && machine.rebootPending ? "\n" + qsTr("A restart is waiting")
                                     + (reasons.length > 0 ? ": " + reasons.join(", ") : "")
                                     : "")

    readonly property bool hasContent: ready && (show !== "tag" || tag !== null)
    visible: hasContent
    implicitWidth: hasContent ? row.implicitWidth + 10 : 0
    implicitHeight: hasContent ? Math.max(row.implicitHeight, 22) : 0

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Rectangle {
            objectName: "machineTag"
            visible: root.tag !== null && root.show !== "name"
            anchors.verticalCenter: parent.verticalCenter
            width: tagText.implicitWidth + 12
            height: tagText.implicitHeight + 4
            radius: 4
            color: root.tag ? root.tag.color : "transparent"
            Text {
                id: tagText
                anchors.centerIn: parent
                text: root.tag ? root.tag.label : ""
                color: root.tagInk
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round((root.compact ? 10 : 11) * Theme.barTextScale)
                font.bold: true
            }
        }
        Text {
            objectName: "machineName"
            visible: root.show !== "tag" && !root.vertical
            anchors.verticalCenter: parent.verticalCenter
            text: root.hostName
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 12 : 13) * Theme.barTextScale)
        }
        Rectangle {
            objectName: "rebootDot"
            visible: root.ready && root.machine.rebootPending
            // Its being there says it (not its colour); said in words too.
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("A restart is waiting")
            anchors.verticalCenter: parent.verticalCenter
            width: 7
            height: 7
            radius: 3.5
            color: Theme.colors.warning
        }
    }

    // The bars' tint follows the tag; the theme's own glass comes back
    // without one, or when this widget goes. Set and taken back by hand,
    // not with a Binding: the widget sits on every screen's bar, and each
    // Binding would put back the value it found - the second one finds the
    // first one's tint and puts that back, so the tint stayed after the tag
    // went (the Windows VM, two screens). Taken back only while it is still
    // the tint this widget gave.
    property color givenTint
    property bool gaveTint: false
    function syncTint() {
        if (tintBars && tag !== null) {
            givenTint = tag.color
            gaveTint = true
            Theme.environmentColor = tag.color
        } else if (gaveTint) {
            gaveTint = false
            if (Qt.colorEqual(Theme.environmentColor, givenTint))
                Theme.environmentColor = undefined // RESET: no tint
        }
    }
    onTagChanged: syncTint()
    onTintBarsChanged: syncTint()
    Component.onCompleted: syncTint()
    // By then the machine service may already be gone (the shell stopping
    // takes the services down too) and the tag with it.
    Component.onDestruction: {
        if (gaveTint && Qt.colorEqual(Theme.environmentColor, givenTint))
            Theme.environmentColor = undefined // RESET: no tint
    }

    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }
    function toggle(tile) {
        if (card.opened) {
            card.close()
        } else {
            root.machine.refresh()
            root.now = Date.now()
            card.openNear(root, tile)
        }
    }
    function keyboardActivate(tile) { toggle(tile || true) }
    TapHandler { onTapped: root.toggle(null) }
    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        return [{ text: qsTr("Copy the computer's name"), enabled: hostName !== "", run: () => {
            nameText.selectAll()
            nameText.copy()
        } }]
    }

    // For "Copy": a TextEdit holds the text the clipboard gets.
    TextEdit { id: clipboardText; visible: false; text: root.summary }
    TextEdit { id: nameText; visible: false; text: root.hostName }

    Popover {
        id: card
        objectName: "machineCard"
        content: Component { ColumnLayout {
            spacing: 10
            RowLayout {
                spacing: 8
                Rectangle {
                    visible: root.tag !== null
                    implicitWidth: cardTag.implicitWidth + 12
                    implicitHeight: cardTag.implicitHeight + 4
                    radius: 4
                    color: root.tag ? root.tag.color : "transparent"
                    Text {
                        id: cardTag
                        anchors.centerIn: parent
                        text: root.tag ? root.tag.label : ""
                        color: root.tagInk
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                        font.bold: true
                    }
                }
                Label {
                    text: root.hostName
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(15 * Theme.textScale)
                    font.bold: true
                }
            }
            GridLayout {
                columns: 2
                columnSpacing: 14
                rowSpacing: 4
                Repeater {
                    model: root.facts.length * 2
                    delegate: Label {
                        required property int index
                        readonly property var fact: root.facts[Math.floor(index / 2)] || ["", ""]
                        readonly property bool isValue: index % 2 === 1
                        objectName: isValue ? "fact:" + fact[0] : ""
                        Layout.alignment: Qt.AlignTop
                        Layout.maximumWidth: isValue ? 320 : -1
                        text: isValue ? fact[1] : fact[0]
                        wrapMode: isValue ? Text.WrapAnywhere : Text.NoWrap
                        color: isValue && fact[0] === qsTr("Restart") ? Theme.colors.warning
                             : isValue ? Theme.colors.text : Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                }
            }
            Button {
                objectName: "machineCopy"
                Layout.alignment: Qt.AlignRight
                text: qsTr("Copy")
                onClicked: {
                    clipboardText.selectAll()
                    clipboardText.copy()
                    text = qsTr("Copied")
                }
            }
        } }
        onClosed: { for (const c of (madeItem ? madeItem.children : [])) if (c.objectName === "machineCopy") c.text = qsTr("Copy") }
    }
}
