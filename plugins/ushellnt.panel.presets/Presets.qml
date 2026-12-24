// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// Presets made of parts: every preset with what it has (bars, look), "Use
// all" or one part of it - each change on trial, kept or back in 15 s -
// and, under them, where each setting of the desktop comes from and which
// ones you changed since, with a button to put one back. Above them: save
// the desktop as a preset of your own, export or import the whole layout
// (one file), lock the bars.
// "Share…" on a preset puts it in one file with a picture of your bars -
// shown first, so you see what goes out - and Import takes such a file
// too: it joins your presets, to use from the list. "From YASB…" takes
// a YASB config.yaml: its bars become ours on trial, and a card lists
// which of its widgets came along and which have no counterpart (custom
// widgets and commands are never imported or run).
Rectangle {
    id: root
    objectName: "presetsPanel"
    // The save row does not wrap: the panel is made at least that wide
    // (Panels::fit, up to what its monitor leaves free) - at a large text
    // size its buttons would be cut off otherwise.
    implicitWidth: headerRow.implicitWidth + 40

    property string pluginId
    // Esc that nothing inside took (a field, a menu, a dialog): the panel
    // closes and the keyboard goes back to where it was opened from.
    Keys.onEscapePressed: event => {
        if (root.pluginId !== "") {
            Shell.closePanel(root.pluginId)
            event.accepted = true
        }
    }
    property var settings: ({})

    property int savedCount: 0
    readonly property var presets: savedCount >= 0 && Shell.languageRevision >= 0 ? Shell.presets() : []
    readonly property var sources: Shell.layoutRevision >= 0 && Shell.canUndo >= 0 ? Shell.presetSources() : []
    readonly property var partTitles: ({ bars: qsTr("Bars"), look: qsTr("Look"), shortcuts: qsTr("Keys") })
    // Whole phrases, not "Use %1": languages differ in the word's form, and
    // three of these stand in one row, so short ones.
    readonly property var useOnePart: ({ bars: qsTr("Use bars", "only this part of a preset"),
                                         look: qsTr("Use look", "only this part of a preset"),
                                         shortcuts: qsTr("Use keys", "only this part of a preset") })
    readonly property var useWhole: ({ bars: qsTr("Use bars", "a preset that has nothing else"),
                                       look: qsTr("Use look", "a preset that has nothing else"),
                                       shortcuts: qsTr("Use keys", "a preset that has nothing else") })
    // The keys the user changed: saved with the preset when ticked.
    readonly property int ownKeys: Shell.layoutRevision >= 0 && savedCount >= 0 ? Shell.ownShortcutCount() : 0
    property string message: ""
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: if (message !== "") Accessible.announce(message)
    // The last YASB import: { widgets: [ { name, type, plugin, note, mapped } ], notes }.
    property var yasbReport: null

    // Sharing one preset: its id and name, the picture shown before export.
    property string sharing: ""
    property string sharingName: ""
    property string sharePicture: ""

    color: Theme.colors.background

    function startShare(id, name) {
        sharing = id
        sharingName = name
        sharePicture = Shell.presetPicture()
        includePicture.checked = sharePicture !== ""
    }
    function shareTo(url) {
        const r = Shell.exportPreset(sharing, url, includePicture.checked ? sharePicture : "", shareAuthor.text)
        if (r.error !== "") {
            message = r.error
            return
        }
        const where = url.toString().replace("file://", "")
        message = r.leftOut.length > 0 ? qsTr("Shared in %1. Left out, as it stays on this computer: %2.").arg(where).arg(r.leftOut.join("; "))
                                       : qsTr("Shared in %1.").arg(where)
        sharing = ""
    }
    function importPreset(url) {
        const r = Shell.importPreset(url)
        savedCount++
        if (r.error !== "") {
            message = r.error
            return
        }
        let text = qsTr("“%1” is among your presets now: use it from the list.").arg(r.name)
        if (r.missing.length > 0)
            text += " " + qsTr("It uses plugins you do not have: %1.").arg(r.missing.join(", "))
        if (r.leftOut.length > 0)
            text += " " + qsTr("Left out: %1.").arg(r.leftOut.join("; "))
        message = text
    }

    function save() {
        const parts = root.ownKeys > 0 ? (saveKeys.checked ? ["bars", "look", "shortcuts"] : ["bars", "look"]) : []
        const id = Shell.savePreset(presetName.text, parts)
        if (id === "") {
            message = Shell.layoutLocked ? qsTr("The bars are locked.") : qsTr("A preset needs a name.")
            return
        }
        presetName.text = ""
        savedCount++
        message = qsTr("Saved as your preset “%1”.").arg(id)
    }
    function exportTo(url) {
        const r = Shell.exportLayout(url)
        if (r.error !== "") {
            message = r.error
            return
        }
        const where = url.toString().replace("file://", "")
        // As a shared preset: what stays on this computer is named.
        message = r.leftOut.length > 0
                ? qsTr("The layout is in %1. Left out, as it stays on this computer: %2.").arg(where).arg(r.leftOut.join("; "))
                : qsTr("The layout is in %1.").arg(where)
    }
    function importFrom(url) {
        const why = Shell.importLayout(url)
        savedCount++ // presets may have come with it
        message = why === "" ? qsTr("On trial: keep it from the bar at the top, or it goes back.") : why
    }

    function importYasb(url) {
        const r = Shell.importYasb(url)
        if (r.error !== "") {
            yasbReport = null
            message = r.error
            return
        }
        yasbReport = r
        message = r.unmapped > 0
                ? qsTr("On trial: keep it from the bar at the top, or it goes back. %n widget(s) came along, see below what did not.", "", r.mapped)
                : qsTr("On trial: keep it from the bar at the top, or it goes back. All %n widget(s) came along.", "", r.mapped)
    }
    FileDialog {
        id: yasbDialog
        title: qsTr("Import the bars of YASB")
        currentFolder: Shell.yasbFolder()
        nameFilters: [qsTr("YASB configuration (config.yaml *.yaml *.yml)")]
        onAccepted: root.importYasb(selectedFile)
    }

    FileDialog {
        id: exportDialog
        title: qsTr("Export the layout")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [qsTr("µShellNT layouts (*.json)")]
        onAccepted: root.exportTo(selectedFile)
    }
    FileDialog {
        id: importDialog
        title: qsTr("Import a layout or a preset")
        nameFilters: [qsTr("µShellNT layouts and presets (*.json *.ushellpreset)"), qsTr("µShellNT presets (*.ushellpreset)"),
                      qsTr("µShellNT layouts (*.json)")]
        onAccepted: selectedFile.toString().toLowerCase().endsWith(".ushellpreset") ? root.importPreset(selectedFile)
                                                                                     : root.importFrom(selectedFile)
    }
    FileDialog {
        id: shareDialog
        title: qsTr("Share a preset")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "ushellpreset"
        nameFilters: [qsTr("µShellNT presets (*.ushellpreset)")]
        onAccepted: root.shareTo(selectedFile)
    }

    function use(id, parts) {
        const done = Shell.applyPreset(id, parts)
        const note = Shell.presetNote()
        if (done)
            message = qsTr("On trial: keep it from the bar at the top, or it goes back.")
                    + (note !== "" ? " " + qsTr("Left out: %1.").arg(note) : "")
        else
            message = note !== "" ? note : qsTr("The layout cannot be changed now (safe mode?).")
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 14

        // The top - what presets are, saving and taking along, a YASB report,
        // sharing - scrolls when it is taller than half the room (a small
        // screen, a large text size), so the presets below keep their room;
        // the keyboard's item kept in view (FocusInView beside it: a
        // ScrollView sizes itself by its one child), PageUp/PageDown paging.
        FocusInView { id: headerInView; flickable: headerScroll.contentItem }
        ScrollView {
            id: headerScroll
            objectName: "headerScroll"
            Layout.fillWidth: true
            // More of the window while something is being shared or imported:
            // its buttons are at the pane's end and must not start out of sight.
            readonly property real share: root.sharing !== "" || root.yasbReport ? 0.75 : 0.5
            Layout.preferredHeight: Math.min(headerColumn.implicitHeight, Math.max(96, (root.height - 40) * share))
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => headerInView.pageKey(event)

            ColumnLayout {
                id: headerColumn
                width: headerScroll.availableWidth
                spacing: 14
                Text {
                    text: qsTr("Presets")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(22 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("A whole desktop in one choice, or one part of it - the bars from one preset, the look from another.")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }

                // Your desktop: save it, take it along, lock it.
                RowLayout {
                    id: headerRow
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        id: presetName
                        objectName: "presetName"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Preset name")
                        Accessible.name: qsTr("Name for a preset of this desktop")
                        enabled: !Shell.layoutLocked
                        onAccepted: root.save()
                    }
                    CheckBox {
                        id: saveKeys
                        objectName: "saveShortcuts"
                        visible: root.ownKeys > 0
                        checked: true
                        text: qsTr("My keys too (%n changed)", "", root.ownKeys)
                        enabled: !Shell.layoutLocked
                        Accessible.name: text
                        Accessible.description: qsTr("The keyboard shortcuts you changed become part of the preset.")
                    }
                    Button {
                        objectName: "savePreset"
                        text: qsTr("Save as preset")
                        enabled: presetName.text.trim() !== "" && !Shell.layoutLocked
                        onClicked: root.save()
                    }
                    Button {
                        objectName: "export"
                        text: qsTr("Export…")
                        onClicked: exportDialog.open()
                    }
                    Button {
                        objectName: "import"
                        text: qsTr("Import…")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("A layout (.json) or a shared preset (.ushellpreset)")
                        enabled: !Shell.layoutLocked
                        onClicked: importDialog.open()
                    }
                    Button {
                        objectName: "importYasb"
                        text: qsTr("From YASB…")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The bars and widgets of a YASB config.yaml, on trial. Its commands are never run.")
                        enabled: !Shell.layoutLocked
                        onClicked: yasbDialog.open()
                    }
                    CheckBox {
                        objectName: "lock"
                        text: qsTr("Lock the bars")
                        checked: Shell.layoutLocked
                        onToggled: Shell.setLayoutLocked(checked)
                    }
                }

                // What came from YASB, and what has no counterpart here.
                Rectangle {
                    objectName: "yasbReport"
                    visible: root.yasbReport !== null
                    Layout.fillWidth: true
                    implicitHeight: yasbColumn.implicitHeight + 20
                    radius: Theme.metrics.radiusSmall
                    color: Theme.colors.card
                    border.color: Theme.colors.surfaceBorder
                    ColumnLayout {
                        id: yasbColumn
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("From YASB")
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(15 * Theme.textScale)
                                font.weight: Font.DemiBold
                            }
                            ToolButton {
                                objectName: "yasbReportClose"
                                text: "×"
                                Accessible.name: qsTr("Close")
                                onClicked: root.yasbReport = null
                            }
                        }
                        Repeater {
                            model: root.yasbReport ? root.yasbReport.widgets : []
                            RowLayout {
                                required property var modelData
                                objectName: "yasbWidget:" + modelData.name
                                Layout.fillWidth: true
                                spacing: 8
                                Text {
                                    text: modelData.mapped ? "✓" : "–"
                                    color: modelData.mapped ? Theme.colors.success : Theme.colors.textSecondary
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(13 * Theme.textScale)
                                }
                                Text {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: modelData.mapped
                                          ? (modelData.note !== "" ? qsTr("%1 → %2 (%3)").arg(modelData.name).arg(modelData.plugin).arg(modelData.note)
                                                                   : qsTr("%1 → %2").arg(modelData.name).arg(modelData.plugin))
                                          : qsTr("%1: %2").arg(modelData.name).arg(modelData.note)
                                    color: modelData.mapped ? Theme.colors.text : Theme.colors.textSecondary
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(12 * Theme.textScale)
                                }
                            }
                        }
                        Repeater {
                            model: root.yasbReport ? root.yasbReport.notes : []
                            Text {
                                required property string modelData
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: modelData
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                            }
                        }
                    }
                }

                // Sharing a preset: the picture that goes with it, seen first.
                Rectangle {
                    objectName: "sharePane"
                    visible: root.sharing !== ""
                    Layout.fillWidth: true
                    implicitHeight: shareColumn.implicitHeight + 20
                    radius: Theme.metrics.radiusSmall
                    color: Theme.colors.card
                    border.color: Theme.colors.accent
                    ColumnLayout {
                        id: shareColumn
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 8
                        Text {
                            text: qsTr("Share “%1”").arg(root.sharingName)
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(15 * Theme.textScale)
                            font.weight: Font.DemiBold
                        }
                        Image {
                            objectName: "sharePicture"
                            visible: root.sharePicture !== ""
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(140, implicitHeight)
                            source: root.sharePicture
                            fillMode: Image.PreserveAspectFit
                            horizontalAlignment: Image.AlignLeft
                            cache: false
                            asynchronous: true
                        }
                        CheckBox {
                            id: includePicture
                            objectName: "includePicture"
                            enabled: root.sharePicture !== ""
                            text: root.sharePicture !== "" ? qsTr("Put this picture of your bars in the file")
                                                           : qsTr("No bar is shown, so there is no picture")
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            visible: includePicture.checked
                            text: qsTr("It shows your bars as they are now - window names and anything else on them included. Look before you share.")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Commands, addresses (such as a calendar's), secrets and paths on this computer stay here.")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            TextField {
                                id: shareAuthor
                                objectName: "shareAuthor"
                                Layout.fillWidth: true
                                placeholderText: qsTr("Your name, shown with it (optional)")
                                maximumLength: 80
                            }
                            Button {
                                objectName: "shareExport"
                                text: qsTr("Export…")
                                highlighted: true
                                onClicked: shareDialog.open()
                            }
                            Button {
                                objectName: "shareCancel"
                                text: qsTr("Cancel")
                                flat: true
                                onClicked: root.sharing = ""
                            }
                        }
                    }
                }
            }
        }

        // The keyboard's card kept in view, PageUp/PageDown paging.
        FocusInView { id: presetsInView; flickable: presetsScroll.contentItem }

        ScrollView {
            id: presetsScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            Keys.onPressed: (event) => presetsInView.pageKey(event)
            ColumnLayout {
                width: root.width - 40
                spacing: 8

                Repeater {
                    model: root.presets
                    delegate: Rectangle {
                        id: card
                        required property var modelData
                        objectName: "preset:" + modelData.id
                        Layout.fillWidth: true
                        implicitHeight: cardRow.implicitHeight + 20
                        radius: Theme.metrics.radiusSmall
                        color: Theme.colors.card
                        border.color: Theme.colors.surfaceBorder
                        RowLayout {
                            id: cardRow
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 12
                            PresetThumbnail {
                                objectName: "thumb:" + card.modelData.id
                                visible: !card.modelData.picture
                                preview: Shell.presetPreview(card.modelData.id)
                            }
                            // A shared preset: the picture it came with.
                            Rectangle {
                                objectName: "picture:" + card.modelData.id
                                visible: !!card.modelData.picture
                                implicitWidth: 128
                                implicitHeight: 80
                                radius: 6
                                clip: true
                                color: Theme.colors.background
                                border.color: Theme.colors.surfaceBorder
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    source: card.modelData.picture || ""
                                    fillMode: Image.PreserveAspectFit
                                    sourceSize.width: 256
                                    asynchronous: true
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Text {
                                    text: card.modelData.name
                                    color: Theme.colors.text
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(15 * Theme.textScale)
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: card.modelData.description
                                    color: Theme.colors.textSecondary
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(12 * Theme.textScale)
                                }
                            }
                            Button {
                                objectName: "share:" + card.modelData.id
                                text: qsTr("Share…")
                                flat: true
                                onClicked: root.startShare(card.modelData.id, card.modelData.name)
                            }
                            Repeater {
                                model: card.modelData.parts.length > 1 ? card.modelData.parts : []
                                delegate: Button {
                                    required property string modelData
                                    objectName: "use:" + card.modelData.id + ":" + modelData
                                    text: root.useOnePart[modelData]
                                    enabled: !Shell.layoutLocked && (modelData !== "shortcuts" || !Shell.fixedByPolicy("shortcuts"))
                                    ToolTip.visible: hovered && modelData === "shortcuts"
                                    ToolTip.text: Shell.fixedByPolicy("shortcuts") ? qsTr("Set by your organisation")
                                                                                   : qsTr("%n shortcut(s) changed", "", card.modelData.shortcutCount)
                                    Accessible.description: modelData === "shortcuts" ? ToolTip.text : ""
                                    onClicked: root.use(card.modelData.id, [modelData])
                                }
                            }
                            Button {
                                objectName: "use:" + card.modelData.id
                                text: card.modelData.parts.length > 1 ? qsTr("Use all") : root.useWhole[card.modelData.parts[0]]
                                highlighted: true
                                enabled: !Shell.layoutLocked
                                onClicked: root.use(card.modelData.id, [])
                            }
                        }
                    }
                }

                // Where the desktop's settings come from.
                Text {
                    Layout.topMargin: 12
                    visible: root.sources.length > 0
                    text: qsTr("Where your settings come from")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(15 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Repeater {
                    model: root.sources
                    delegate: RowLayout {
                        id: source
                        required property var modelData
                        objectName: "source:" + modelData.key
                        Layout.fillWidth: true
                        spacing: 10
                        Text {
                            Layout.preferredWidth: 150
                            text: source.modelData.key
                            color: Theme.colors.text
                            font.family: Theme.fonts.mono || Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Text {
                            Layout.fillWidth: true
                            text: source.modelData.changed
                                  ? qsTr("%1 from “%2”, changed by you").arg(root.partTitles[source.modelData.part]).arg(source.modelData.presetName)
                                  : qsTr("%1 from “%2”").arg(root.partTitles[source.modelData.part]).arg(source.modelData.presetName)
                            color: source.modelData.changed ? Theme.colors.accent : Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        Button {
                            objectName: "reset:" + source.modelData.key
                            visible: source.modelData.changed
                            flat: true
                            text: qsTr("Put back")
                            onClicked: Shell.resetSetting(source.modelData.key)
                        }
                    }
                }
            }
        }

        Text {
            Layout.fillWidth: true
            visible: root.message !== ""
            text: root.message
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
    }
}
