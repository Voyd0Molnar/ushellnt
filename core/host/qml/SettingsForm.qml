// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// A plugin's settings page, built from its manifest (Shell.surfaceSettings
// or Shell.widgetSettings): a switch, a list, a number box or a text field
// per setting. Each change is saved at once - the bar or the widget shows it
// while the card stays open - and is one undo step; ↺ puts the default back.
//
//   SettingsForm { fields: Shell.surfaceSettings(window); onEdited: (key, value) => … }
ColumnLayout {
    id: form

    // [{ key, type, title, description, value, default, minimum, maximum, usual, smallest, options }]
    property var fields: []
    // A heading over the fields, e.g. the plugin's name.
    property string title

    // A setting changed; null: back to its default.
    signal edited(string key, var value)

    spacing: 10

    Text {
        visible: form.title !== ""
        text: form.title
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(15 * Theme.textScale)
        font.weight: Font.DemiBold
    }
    Text {
        objectName: "noSettings"
        visible: form.fields.length === 0
        text: qsTr("Nothing to set here.")
        color: Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(13 * Theme.textScale)
    }

    // By index, not by value: after a change the page is read again, and the
    // rows (a spin box being clicked, a field being typed in) must stay.
    Repeater {
        model: form.fields.length
        delegate: RowLayout {
            id: field
            required property int index
            readonly property var modelData: form.fields[index] || ({ key: "", type: "", options: [] })
            readonly property string key: modelData.key
            readonly property string type: modelData.type
            readonly property bool notDefault: JSON.stringify(modelData.value) !== JSON.stringify(modelData["default"])
            // The label is a Text of its own, so each control carries it for
            // Narrator: name = the setting's title, description = its help.
            readonly property string label: modelData.title || key
            // Set by the administrator's policy ("fixed": true): shown, not
            // changed, and said so - also to Narrator.
            readonly property bool fixed: modelData.fixed === true
            readonly property string help: fixed ? qsTr("Set by your organisation") : (modelData.description || "")
            objectName: "setting:" + key
            spacing: 10
            Layout.fillWidth: true

            Text {
                Layout.fillWidth: true
                Layout.preferredWidth: 220
                text: field.modelData.title || field.key
                wrapMode: Text.Wrap
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
                ToolTip.text: field.help
                ToolTip.visible: tipHover.hovered && ToolTip.text !== ""
                ToolTip.delay: 500
                HoverHandler { id: tipHover }
            }

            Switch {
                objectName: "control"
                Accessible.name: field.label
                Accessible.description: field.help
                visible: field.type === "boolean"
                enabled: !field.fixed
                checked: field.modelData.value === true
                onToggled: form.edited(field.key, checked)
            }
            ComboBox {
                objectName: "control"
                Accessible.name: field.label
                Accessible.description: field.help
                visible: field.type === "enum"
                enabled: !field.fixed
                Layout.preferredWidth: 220
                model: field.modelData.options || []
                textRole: "title"
                valueRole: "value"
                currentIndex: (field.modelData.options || []).findIndex(o => String(o.value) === String(field.modelData.value))
                onActivated: index => form.edited(field.key, field.modelData.options[index].value)
            }
            // Whole numbers: each step is saved, so the bar shows it at once.
            SpinBox {
                id: number
                objectName: "control"
                Accessible.name: field.label
                Accessible.description: field.help
                visible: field.type === "integer"
                enabled: !field.fixed
                from: field.modelData.minimum !== undefined ? field.modelData.minimum : 0
                to: field.modelData.maximum !== undefined ? field.modelData.maximum : 100000
                value: field.type === "integer" ? Number(field.modelData.value) || 0 : 0
                editable: true
                // 0 may stand for "as usual" ("usual" and "smallest" in the
                // manifest). A step up from it starts at what that is - 1
                // made the bar as small as it goes - and a step down from
                // the smallest is 0 again.
                function meant(was, now) {
                    const least = field.modelData.smallest || 0
                    if (now <= 0 || now >= least)
                        return now
                    if (was === 0 && now === stepSize)
                        return field.modelData.usual || least
                    return was === least && now === was - stepSize ? 0 : least
                }
                onValueModified: {
                    const v = meant(Number(field.modelData.value) || 0, value)
                    const other = v !== value
                    form.edited(field.key, v)
                    if (other)
                        value = Qt.binding(() => field.type === "integer" ? Number(field.modelData.value) || 0 : 0)
                }
                // Tab can land on the field inside (Qt 6.8.3, VM run 13: three
                // unnamed QQuickTextInput in the bar's settings): Narrator
                // reads the setting's name there too.
                Binding {
                    target: number.contentItem
                    property: "Accessible.name"
                    value: field.label
                }
            }
            // Numbers with a fraction, text and colours: saved when the field is left.
            TextField {
                objectName: "control"
                Accessible.name: field.label
                Accessible.description: field.help
                visible: field.type === "number" || field.type === "string" || field.type === "color"
                enabled: !field.fixed
                Layout.preferredWidth: 220
                text: field.modelData.value !== undefined && field.modelData.value !== null ? String(field.modelData.value) : ""
                validator: field.type === "number" ? numberCheck : null
                onEditingFinished: {
                    if (text === String(field.modelData.value))
                        return
                    form.edited(field.key, field.type === "number" ? Number(text) : text)
                }
                DoubleValidator { id: numberCheck; locale: "C" }
            }
            Text {
                objectName: "fixed"
                visible: field.fixed
                text: qsTr("Set by your organisation")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.textScale)
            }
            ToolButton {
                objectName: "reset"
                text: "↺"
                Accessible.name: qsTr("Back to the default: %1").arg(field.label)
                enabled: field.notDefault && !field.fixed
                opacity: enabled ? 1 : 0.3
                onClicked: form.edited(field.key, null)
                ToolTip.text: qsTr("Back to the default")
                ToolTip.visible: hovered
                ToolTip.delay: 500
            }
        }
    }
}
