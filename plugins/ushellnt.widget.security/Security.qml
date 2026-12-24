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

// Security state (security/1): a shield - red when a protection is off,
// yellow when something needs a look (out of date, updates waiting), green
// when all is well. A click lists antivirus, firewall, encryption and
// updates, each with a link to the system's own page. Shown only while
// something is off or needs a look, unless "always" is on; what cannot be
// told ("unknown") does not count.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var security: Services.get("security", 1)
    readonly property bool ready: security !== null && security.available
    readonly property var checks: ready && security.checks ? security.checks : []
    readonly property string worst: checks.some(c => c.state === "off") ? "off"
                                  : checks.some(c => c.state === "warning") ? "warning" : "ok"
    readonly property color tone: worst === "off" ? Theme.colors.error
                                : worst === "warning" ? Theme.colors.warning : Theme.colors.success

    function title(id) {
        switch (id) {
        case "antivirus": return qsTr("Protection")
        case "firewall": return qsTr("Firewall")
        case "encryption": return qsTr("Disk encryption")
        case "updates": return qsTr("Updates")
        default: return id
        }
    }
    readonly property string tip: checks.filter(c => c.state === "off" || c.state === "warning")
                                        .map(c => title(c.id) + ": " + Shell.providerText(c, "detail", "security")).join("\n")
                                  || qsTr("Security: all is well")

    visible: checks.length > 0 && (worst !== "ok" || settings.always === true)
    implicitWidth: visible ? 28 : 0
    implicitHeight: visible ? 24 : 0

    // The shield.
    Shape {
        id: shield
        objectName: "shield"
        readonly property color tone: root.tone
        anchors.centerIn: parent
        width: root.compact ? 14 : 16
        height: width * 1.2
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: shield.tone
            strokeWidth: 1.5
            fillColor: Qt.alpha(shield.tone, 0.35)
            startX: shield.width / 2; startY: 0.5
            PathLine { x: shield.width - 0.5; y: shield.height * 0.18 }
            PathQuad { x: shield.width / 2; y: shield.height - 0.5; controlX: shield.width - 0.5; controlY: shield.height * 0.75 }
            PathQuad { x: 0.5; y: shield.height * 0.18; controlX: 0.5; controlY: shield.height * 0.75 }
            PathLine { x: shield.width / 2; y: 0.5 }
        }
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
            root.security.refresh()
            card.openNear(root, tile)
        }
    }
    function keyboardActivate(tile) { toggle(tile || true) }
    TapHandler { onTapped: root.toggle(null) }
    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        return [{ text: qsTr("Windows Security"), run: () => root.security.openSettings("antivirus") }]
    }

    Popover {
        id: card
        objectName: "securityCard"
        content: Component { ColumnLayout {
            spacing: 8
            Repeater {
                model: root.checks.length
                delegate: RowLayout {
                    id: entry
                    required property int index
                    readonly property var c: root.checks[index] || ({ id: "", state: "unknown", detail: "" })
                    objectName: "check:" + c.id
                    spacing: 10
                    Rectangle {
                        implicitWidth: 8
                        implicitHeight: 8
                        radius: 4
                        color: entry.c.state === "off" ? Theme.colors.error : entry.c.state === "warning" ? Theme.colors.warning
                             : entry.c.state === "ok" ? Theme.colors.success : Theme.colors.textSecondary
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Layout.minimumWidth: 220
                        Label { text: root.title(entry.c.id); color: Theme.colors.text; font.family: Theme.fonts.ui; font.pixelSize: Math.round(13 * Theme.textScale) }
                        Label {
                            text: Shell.providerText(entry.c, "detail", "security")
                            color: entry.c.state === "off" ? Theme.colors.error : Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                    }
                    PopoverLink {
                        objectName: "open"
                        text: qsTr("Open")
                        Accessible.name: root.title(entry.c.id) + ": " + text
                        onClicked: { root.security.openSettings(entry.c.id); card.close() }
                    }
                }
            }
        } }
    }
}
