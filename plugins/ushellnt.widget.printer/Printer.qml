// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The printer (office/1): the default printer, red when it is offline, out
// of paper, jammed or in error, with the number of jobs waiting. A click
// shows its state and queue - cancel a stuck job - and the other printers
// that have jobs. No room without a printer.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var office: Services.get("office", 1)
    readonly property bool ready: office !== null && office.available
    readonly property var printers: ready && office.printers ? office.printers : []
    readonly property var main: printers.find(p => p.isDefault) || printers[0] || null
    // By id: the list's objects are new ones whenever it is read.
    readonly property var shown: main ? printers.filter(p => p.id === main.id || (p.jobs && p.jobs.length > 0)) : []
    readonly property int jobCount: main && main.jobs ? main.jobs.length : 0
    readonly property bool trouble: main !== null && ["offline", "paper", "jam", "error"].indexOf(main.state) >= 0

    function stateText(state) {
        switch (state) {
        case "offline": return qsTr("Offline")
        case "paper": return qsTr("Out of paper")
        case "jam": return qsTr("Paper jam")
        case "error": return qsTr("Needs attention")
        case "paused": return qsTr("Paused")
        case "printing": return qsTr("Printing")
        default: return qsTr("Ready")
        }
    }
    readonly property string tip: main ? main.name + ": " + stateText(main.state)
                                         + (jobCount > 0 ? "\n" + qsTr("%n job(s) waiting", "", jobCount) : "") : ""

    visible: main !== null
    implicitWidth: visible ? row.implicitWidth + 8 : 0
    implicitHeight: visible ? 24 : 0

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 3
        // A printer: the paper above, the body below.
        Item {
            objectName: "printerIcon"
            readonly property color tone: root.trouble ? Theme.colors.error
                                        : root.main && root.main.state === "paused" ? Theme.colors.warning : Theme.colors.text
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 15 : 17
            height: width
            Rectangle { x: parent.width * 0.22; width: parent.width * 0.56; height: parent.height * 0.4; color: "transparent"; border.width: 1.5; border.color: parent.tone }
            Rectangle { y: parent.height * 0.32; width: parent.width; height: parent.height * 0.45; radius: 2; color: parent.tone }
            Rectangle { x: parent.width * 0.22; y: parent.height * 0.68; width: parent.width * 0.56; height: parent.height * 0.32; color: Theme.colors.background; border.width: 1.5; border.color: parent.tone }
        }
        Text {
            objectName: "jobCount"
            visible: root.jobCount > 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.jobCount
            color: root.trouble ? Theme.colors.error : Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 11 : 12) * Theme.barTextScale)
            font.bold: true
        }
    }

    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }
    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(root, tile || true) }
    TapHandler { onTapped: card.opened ? card.close() : card.openNear(root) }

    Popover {
        id: card
        objectName: "printerCard"
        content: Component { ColumnLayout {
            spacing: 10
            Repeater {
                model: root.shown.length
                delegate: ColumnLayout {
                    id: entry
                    required property int index
                    readonly property var p: root.shown[index] || ({ id: "", name: "", state: "ready", jobs: [] })
                    objectName: "printer:" + p.id
                    spacing: 4
                    RowLayout {
                        spacing: 10
                        Label {
                            text: entry.p.name + (entry.p.isDefault ? "  ·  " + qsTr("default") : "")
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            font.bold: true
                            Layout.minimumWidth: 160
                            Layout.fillWidth: true
                        }
                        Label {
                            text: root.stateText(entry.p.state)
                            color: ["offline", "paper", "jam", "error"].indexOf(entry.p.state) >= 0 ? Theme.colors.error
                                 : entry.p.state === "paused" ? Theme.colors.warning : Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                    }
                    Label {
                        visible: !entry.p.jobs || entry.p.jobs.length === 0
                        text: qsTr("Nothing waiting")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    Repeater {
                        model: entry.p.jobs ? entry.p.jobs.length : 0
                        delegate: RowLayout {
                            id: job
                            required property int index
                            readonly property var j: entry.p.jobs[index] || ({ id: 0, document: "", owner: "", state: "" })
                            objectName: "job:" + j.id
                            spacing: 10
                            Label {
                                text: job.j.document
                                elide: Text.ElideMiddle
                                Layout.maximumWidth: 220
                                Layout.fillWidth: true
                                color: job.j.state === "error" ? Theme.colors.error : Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                            }
                            Label { text: job.j.owner; color: Theme.colors.textSecondary; font.family: Theme.fonts.ui; font.pixelSize: Math.round(11 * Theme.textScale) }
                            Button {
                                objectName: "cancelJob"
                                text: qsTr("Cancel")
                                onClicked: root.office.cancelJob(entry.p.id, job.j.id)
                            }
                        }
                    }
                }
            }
            PopoverLink {
                objectName: "printerSettings"
                text: qsTr("Printers…")
                onClicked: { root.office.openSettings("printers"); card.close() }
            }
        } }
    }
}
