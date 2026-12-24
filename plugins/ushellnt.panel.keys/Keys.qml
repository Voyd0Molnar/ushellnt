// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Keyboard shortcuts panel: the shell's system-wide keys
// (core/host/shortcuts.h - the search, the Control Center, the
// keys sheet, the microphone's mute, a problem report), each with the
// keys it has now. "Change" waits for a key
// to be pressed: Esc leaves it as it was, Backspace takes the key away;
// any other key with Ctrl+Alt (Shift may be added) is checked at once
// (`ushellnt msg shortcut check`) and kept in the layout when the shell
// takes it (one undo step) - registered again at once, no restart. Keys
// Windows keeps, keys AltGr types a character with on a keyboard of the
// shell's languages and keys another of the shell's shortcuts has are
// refused, with the reason. While it waits the system-wide keys are let
// go (`shortcuts pause`), so pressing the palette's key here reaches the
// panel. Every other key the shell answers (in a bar, a panel, a card) is
// on the welcome's Keys page ("Show all keys").
Rectangle {
    id: root

    property string pluginId
    // Esc that nothing inside took (a field, a menu, a dialog): the panel
    // closes and the keyboard goes back to where it was opened from.
    Keys.onEscapePressed: event => {
        if (root.capturing === "" && root.pluginId !== "") {
            Shell.closePanel(root.pluginId)
            event.accepted = true
        }
    }
    property var settings: ({})

    // { id, keys, fallback, what } of the ones the user may change.
    property var rows: []
    property string message: ""
    property string capturing: "" // the id waiting for a key, or ""
    // The administrator's policy sets "shortcuts": nothing here changes them.
    readonly property bool fixed: (Shell.policy.fixed || []).indexOf("shortcuts") >= 0
    onMessageChanged: if (message !== "") Accessible.announce(message)

    color: Theme.colors.background

    function reload() {
        const out = []
        for (const line of String(Shell.command(["shortcuts", "tsv"]).output || "").split("\n")) {
            const f = line.split("\t")
            if (f.length >= 7 && f[1] === "global" && f[3] === "1")
                out.push({ id: f[0], keys: f[4], fallback: f[5], what: f[6], state: f[7] || "" })
        }
        rows = out
    }
    Component.onCompleted: reload()
    Connections {
        target: Shell
        function onLayoutChanged() { root.reload() }
    }
    Component.onDestruction: if (capturing !== "") Shell.command(["shortcuts", "resume"])

    function title(id) {
        switch (id) {
        case "palette": return qsTr("Search")
        case "controlCenter": return qsTr("Control Center")
        case "keySheet": return qsTr("These keys (the welcome's Keys page)")
        case "microphoneMute": return qsTr("Mute or unmute the microphone for every app")
        case "bugReport": return qsTr("Report a problem")
        default: return id
        }
    }
    // A refusal from `shortcut check` / `shortcut <id> <keys>` ("code: detail").
    function why(output) {
        const text = String(output || "")
        const colon = text.indexOf(":")
        const code = colon < 0 ? text : text.slice(0, colon)
        const detail = colon < 0 ? "" : text.slice(colon + 1).trim()
        switch (code) {
        case "notAKey": return qsTr("That is not one key combination.")
        case "needsCtrlAlt": return qsTr("Use Ctrl+Alt with a key (Shift may be added), or F13 to F24: other keys belong to the apps.")
        case "unsupported": return qsTr("Only a letter, a digit, Space or F1 to F24 can be a system-wide key.")
        case "windows": return qsTr("Windows keeps this key for itself: %1.").arg(detail)
        case "altgr": return qsTr("On some keyboards this key types a character with AltGr: %1.").arg(detail)
        case "taken": return qsTr("Already in use: %1.").arg(detail)
        case "locked": return qsTr("The layout is locked.")
        case "policy": return qsTr("Your administrator set these keys.")
        case "fixed": return qsTr("This key cannot be changed.")
        default: return text
        }
    }
    // The pressed key as the shell writes keys, or "" for one it does not take.
    function keyText(event) {
        let name = ""
        const k = event.key
        if (k >= Qt.Key_A && k <= Qt.Key_Z)
            name = String.fromCharCode(k)
        else if (k >= Qt.Key_0 && k <= Qt.Key_9)
            name = String.fromCharCode(k)
        else if (k === Qt.Key_Space)
            name = "Space"
        else if (k >= Qt.Key_F1 && k <= Qt.Key_F24)
            name = "F" + (k - Qt.Key_F1 + 1)
        if (name === "")
            return ""
        let mods = ""
        if (event.modifiers & Qt.ControlModifier) mods += "Ctrl+"
        if (event.modifiers & Qt.AltModifier) mods += "Alt+"
        if (event.modifiers & Qt.ShiftModifier) mods += "Shift+"
        if (event.modifiers & Qt.MetaModifier) mods += "Win+"
        return mods + name
    }
    function startCapture(id) {
        message = ""
        capturing = id
        Shell.command(["shortcuts", "pause"])
    }
    function endCapture() {
        if (capturing === "")
            return
        capturing = ""
        Shell.command(["shortcuts", "resume"])
    }
    function apply(id, keys) {
        const r = Shell.command(["shortcut", id, keys])
        endCapture()
        if (!r.ok) {
            message = why(r.output)
            return
        }
        reload()
        message = r.output === "none" ? qsTr("%1 has no key now.").arg(title(id))
                                      : qsTr("%1: %2").arg(title(id)).arg(Shell.keyNames(r.output))
    }
    function pressed(id, event) {
        event.accepted = true
        if (event.key === Qt.Key_Escape) {
            endCapture()
            message = qsTr("Left as it was.")
            return
        }
        if ((event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) && event.modifiers === Qt.NoModifier) {
            apply(id, "none")
            return
        }
        if (event.key === Qt.Key_Control || event.key === Qt.Key_Alt || event.key === Qt.Key_Shift
                || event.key === Qt.Key_Meta || event.key === Qt.Key_AltGr)
            return // still pressing the modifiers
        const keys = keyText(event)
        if (keys === "") {
            message = why("unsupported")
            return
        }
        const check = Shell.command(["shortcut", "check", id, keys])
        if (!check.ok) {
            message = Shell.keyNames(keys) + " - " + why(check.output)
            return // still waiting: another key may do
        }
        apply(id, keys)
    }

    // The widest keys in the list, in the shell's language ("Strg+Alt+
    // Umschalt+Leertaste"): every row's button is as wide, so they line up.
    FontMetrics {
        id: keysMetrics
        font: allKeys.font
    }
    readonly property real keysWidth: rows.reduce((w, r) => Math.max(w, keysMetrics.advanceWidth(shown(r.keys))), 0)
    // qsTr() in any case: a binding that asked for a translation is made
    // again when the language changes, one with the key names alone is not.
    function shown(keys) {
        const none = qsTr("None")
        return keys !== "" ? Shell.keyNames(keys) : none
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        Label {
            text: qsTr("Keyboard shortcuts")
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(20 * Theme.textScale)
            font.weight: Font.DemiBold
            color: Theme.colors.text
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Keys that work everywhere, in any app. Choose a shortcut, then press the new keys: Esc leaves it as it was, Backspace takes the key away.")
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        // The administrator's policy sets the keys: shown, not changed.
        Label {
            objectName: "keysFixed"
            visible: root.fixed
            Layout.fillWidth: true
            text: qsTr("Set by your organisation")
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
            font.pixelSize: Math.round(12 * Theme.textScale)
        }

        FocusInView { id: rowsInView; flickable: rowsScroll.contentItem }
        ScrollView {
            id: rowsScroll
            objectName: "rowsScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => { if (root.capturing === "") rowsInView.pageKey(event) }

            ColumnLayout {
                width: rowsScroll.availableWidth
                spacing: 8

                Repeater {
                    model: root.rows
                    delegate: RowLayout {
                        id: row
                        required property var modelData
                        readonly property bool waiting: root.capturing === modelData.id
                        objectName: "row:" + modelData.id
                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                Layout.fillWidth: true
                                text: root.title(row.modelData.id)
                                wrapMode: Text.Wrap
                                color: Theme.colors.text
                                font.pixelSize: Math.round(13 * Theme.textScale)
                            }
                            // Another program registered the key first: the shell does not hear it.
                            Label {
                                objectName: "taken:" + row.modelData.id
                                visible: row.modelData.state === "taken"
                                Layout.fillWidth: true
                                text: qsTr("Another program uses this key - choose another")
                                wrapMode: Text.Wrap
                                color: Theme.colors.textSecondary
                                font.pixelSize: Math.round(11 * Theme.textScale)
                            }
                        }
                        // The capture: focused, it hears every key while waiting.
                        Button {
                            id: capture
                            objectName: "keys:" + row.modelData.id
                            Layout.preferredWidth: Math.max(Math.round(200 * Theme.textScale),
                                                            Math.ceil(root.keysWidth) + leftPadding + rightPadding + 4)
                            text: row.waiting ? qsTr("Press the new keys…")
                                              : root.shown(row.modelData.keys)
                            highlighted: row.waiting
                            enabled: !root.fixed
                            Accessible.name: qsTr("%1: %2").arg(root.title(row.modelData.id))
                                             .arg(row.modelData.keys !== "" ? Shell.keyNames(row.modelData.keys) : qsTr("no key"))
                            Accessible.description: root.fixed ? qsTr("Set by your organisation")
                                                  : row.waiting ? qsTr("Press the new keys. Esc leaves it as it was, Backspace takes the key away.")
                                                                : (row.modelData.state === "taken"
                                                                   ? qsTr("Another program uses this key. Press Enter to choose another.")
                                                                   : qsTr("Press Enter to change it."))
                            onClicked: if (!row.waiting) { root.startCapture(row.modelData.id); forceActiveFocus() }
                            Keys.onPressed: (event) => {
                                if (row.waiting)
                                    root.pressed(row.modelData.id, event)
                            }
                            onActiveFocusChanged: if (!activeFocus && row.waiting) root.endCapture()
                        }
                        Button {
                            objectName: "default:" + row.modelData.id
                            text: qsTr("Default")
                            enabled: row.modelData.keys !== row.modelData.fallback && !row.waiting && !root.fixed
                            Accessible.name: qsTr("Back to %1").arg(Shell.keyNames(row.modelData.fallback))
                            onClicked: root.apply(row.modelData.id, "default")
                        }
                        Button {
                            objectName: "none:" + row.modelData.id
                            text: qsTr("None")
                            // Also while the new keys are waited for: that is
                            // when one sees the key is not wanted at all.
                            enabled: row.modelData.keys !== "" && !root.fixed
                            Accessible.name: qsTr("No key for %1").arg(root.title(row.modelData.id))
                            onClicked: root.apply(row.modelData.id, "none")
                        }
                    }
                }
            }
        }

        Label {
            objectName: "message"
            visible: root.message !== ""
            Layout.fillWidth: true
            text: root.message
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            Button {
                id: allKeys
                objectName: "allKeys"
                text: qsTr("Show all keys")
                onClicked: Shell.command(["welcome", "keys"])
            }
        }
    }
}
