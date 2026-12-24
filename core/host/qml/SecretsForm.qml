// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The "secret" settings of a plugin - API keys, tokens - kept in the
// secrets store (Secrets, core/common/secrets.h), never in the layout. A key
// is typed into a hidden field and saved; afterwards the page shows only
// that it is set and its last four characters, with Remove. A key is never
// shown back, so changing one means typing it again.
//
//   SecretsForm { plugin: "ushellnt.aiusage"; onSaved: (key) => service.refresh() }
ColumnLayout {
    id: form

    // The plugin whose secrets these are.
    property string plugin
    // A heading over the fields.
    property string title
    // [{ key, title, description, set, hint }], read again after each change.
    property var fields: []

    // A key was saved, or taken out (removed).
    signal saved(string key)
    signal removed(string key)

    function reload() { fields = plugin !== "" ? Secrets.fields(plugin) : [] }
    // The test's and the field's way in: false when the store refused it.
    function save(key, value) {
        const ok = Secrets.set(plugin, key, value)
        if (ok) {
            reload()
            saved(key)
        }
        return ok
    }
    function remove(key) {
        const ok = Secrets.forget(plugin, key)
        if (ok) {
            reload()
            removed(key)
        }
        return ok
    }

    onPluginChanged: reload()
    Component.onCompleted: reload()
    Connections {
        target: Secrets
        function onChanged(pluginId) {
            if (pluginId === form.plugin)
                form.reload()
        }
    }

    spacing: 8

    Text {
        visible: form.title !== ""
        text: form.title
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(13 * Theme.textScale)
        font.weight: Font.DemiBold
    }

    Repeater {
        model: form.fields.length
        delegate: ColumnLayout {
            id: field
            required property int index
            readonly property var modelData: form.fields[index] || ({ key: "", set: false })
            readonly property string key: modelData.key
            property bool editing: false
            objectName: "secret:" + key
            spacing: 4
            Layout.fillWidth: true

            Text {
                text: field.modelData.title || field.key
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            Text {
                visible: (field.modelData.description || "") !== ""
                text: field.modelData.description || ""
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.textScale)
                Layout.fillWidth: true
                Layout.maximumWidth: 300
                wrapMode: Text.Wrap
            }

            // Set: what of it may be seen, Replace and Remove.
            RowLayout {
                visible: field.modelData.set && !field.editing
                spacing: 8
                Text {
                    objectName: "hint"
                    text: qsTr("Set: %1").arg(field.modelData.hint || "••••")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.mono
                    font.pixelSize: Math.round(11 * Theme.textScale)
                    Layout.fillWidth: true
                }
                Button {
                    objectName: "replace"
                    text: qsTr("Replace")
                    onClicked: field.editing = true
                }
                Button {
                    objectName: "remove"
                    text: qsTr("Remove")
                    onClicked: form.remove(field.key)
                }
            }

            // Not set (or being replaced): a hidden field and Save.
            RowLayout {
                visible: !field.modelData.set || field.editing
                spacing: 8
                TextField {
                    id: input
                    objectName: "input"
                    echoMode: TextInput.Password
                    placeholderText: qsTr("Paste the key")
                    inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    Layout.fillWidth: true
                    Layout.minimumWidth: 180
                    onAccepted: saveButton.clicked()
                }
                Button {
                    id: saveButton
                    objectName: "save"
                    text: qsTr("Save")
                    enabled: input.text.trim() !== ""
                    onClicked: {
                        if (form.save(field.key, input.text)) {
                            input.clear()
                            field.editing = false
                        }
                    }
                }
                Button {
                    visible: field.editing
                    text: qsTr("Cancel")
                    onClicked: {
                        input.clear()
                        field.editing = false
                    }
                }
            }
        }
    }

    Text {
        visible: form.fields.length > 0
        text: qsTr("Kept in %1, not in the layout: an exported layout or a shared preset never carries it.").arg(Secrets.where)
        color: Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(10 * Theme.textScale)
        wrapMode: Text.Wrap
        Layout.fillWidth: true
        Layout.maximumWidth: 300
    }
}
