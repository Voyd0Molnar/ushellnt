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

// Editing one of the user's own cards: its title, its items (rename, move,
// remove) and adding one - picked from lists, never typed as a command: a
// switch, one of the shell's own commands, an app, a file, a folder, a web
// address or a page of Windows' Settings. Each change is one undo step
// (MyCards).
ColumnLayout {
    id: editor
    objectName: "myCardEditor"
    spacing: 8

    property string cardId
    property var info: MyCards.card(cardId)
    readonly property var items: info && info.items ? info.items : []
    signal said(string reason)
    signal finished()

    readonly property var apps: Services.get("apps", 1, ["installed"], editor)

    Connections {
        target: MyCards
        function onChanged() { editor.info = MyCards.card(editor.cardId) }
    }

    // What a switch can be.
    readonly property var switchChoices: [
        { state: "mode:cinema", label: qsTr("Cinema mode") },
        { state: "mode:game", label: qsTr("Game mode") },
        { state: "mode:presentation", label: qsTr("Presentation mode") },
        { state: "layoutLock", label: qsTr("Lock the layout") },
        { state: "followTextScale", label: qsTr("Follow Windows' text size") }
    ]
    // Pages of Windows' Settings worth a button ("ms-settings:<page>").
    readonly property var settingsChoices: [
        { target: "ms-settings:display", label: qsTr("Display") },
        { target: "ms-settings:nightlight", label: qsTr("Night light") },
        { target: "ms-settings:sound", label: qsTr("Sound") },
        { target: "ms-settings:apps-volume", label: qsTr("Volume of each app") },
        { target: "ms-settings:bluetooth", label: qsTr("Bluetooth and devices") },
        { target: "ms-settings:network-status", label: qsTr("Network") },
        { target: "ms-settings:network-wifi", label: qsTr("Wi-Fi") },
        { target: "ms-settings:network-vpn", label: qsTr("VPN") },
        { target: "ms-settings:personalization-background", label: qsTr("Background") },
        { target: "ms-settings:colors", label: qsTr("Colours") },
        { target: "ms-settings:easeofaccess-display", label: qsTr("Text size") },
        { target: "ms-settings:powersleep", label: qsTr("Power and sleep") },
        { target: "ms-settings:batterysaver", label: qsTr("Battery") },
        { target: "ms-settings:quiethours", label: qsTr("Notifications and do not disturb") },
        { target: "ms-settings:privacy-microphone", label: qsTr("Microphone privacy") },
        { target: "ms-settings:privacy-webcam", label: qsTr("Camera privacy") },
        { target: "ms-settings:printers", label: qsTr("Printers and scanners") },
        { target: "ms-settings:appsfeatures", label: qsTr("Installed apps") },
        { target: "ms-settings:startupapps", label: qsTr("Startup apps") },
        { target: "ms-settings:windowsupdate", label: qsTr("Windows Update") }
    ]
    // The shell's own commands to pick from, as the palette offers them.
    function shellChoices() {
        const list = []
        const add = (label, action) => { if (MyCards.allowedAction(action)) list.push({ label: label, action: action }) }
        add(qsTr("End the mode"), ["mode", "off"])
        for (const p of Shell.presets())
            add(qsTr("Preset: %1").arg(p.name), ["preset", p.id])
        const pads = Shell.command(["scratchpad"])
        for (const line of String(pads.ok ? pads.output : "").split("\n")) {
            const name = line.split(":")[0]
            if (name && line.indexOf(":") > 0)
                add(qsTr("Scratchpad: %1").arg(name), ["scratchpad", name])
        }
        for (const line of String(Shell.command(["panels"]).output || "").split("\n").filter(l => l)) {
            const [id, name] = line.split("\t")
            add(qsTr("Open: %1").arg(name || id), ["panel", id, "open"])
        }
        add(qsTr("Colours: the theme's own"), ["colors", "theme"])
        for (const name of String(Shell.command(["schemes"]).output || "").split("\n").filter(n => n))
            add(qsTr("Colours: %1").arg(name), ["colors", name])
        for (const line of String(Shell.command(["themes"]).output || "").split("\n").filter(l => l)) {
            const [id, name] = line.split("\t")
            add(qsTr("Theme: %1").arg(name || id), ["theme", id])
        }
        add(qsTr("Open the search"), ["palette", "open"])
        add(qsTr("Lock the layout"), ["layout", "lock"])
        return list
    }
    property var shellList: []
    property var appList: []
    function refreshChoices() {
        shellList = shellChoices()
        const out = []
        if (apps && apps.installed) {
            for (let i = 0; i < appRows.count; ++i) {
                const a = appRows.objectAt(i)
                if (a)
                    out.push({ label: a.name || a.appId, app: a.appId })
            }
        }
        appList = out
    }
    Instantiator {
        id: appRows
        model: editor.apps ? editor.apps.installed : null
        delegate: QtObject {
            required property var appId
            required property var name
            // A replica's rows arrive empty and fill in later: listed again then.
            readonly property var signature: [appId, name]
            onSignatureChanged: Qt.callLater(editor.refreshChoices)
        }
        onObjectAdded: Qt.callLater(editor.refreshChoices)
        onObjectRemoved: Qt.callLater(editor.refreshChoices)
    }
    Component.onCompleted: refreshChoices()

    function add(item) { editor.said(MyCards.addItem(editor.cardId, item)) }

    // The title.
    RowLayout {
        Layout.fillWidth: true
        TextField {
            id: title
            objectName: "myCardTitle"
            Layout.fillWidth: true
            text: editor.info.title || ""
            placeholderText: qsTr("The card's name")
            maximumLength: 60
            onEditingFinished: if (text !== (editor.info.title || "")) editor.said(MyCards.renameCard(editor.cardId, text))
            Accessible.name: qsTr("The card's name")
        }
        Button {
            objectName: "myCardDelete"
            flat: true
            text: qsTr("Delete the card")
            onClicked: {
                const why = MyCards.removeCard(editor.cardId)
                editor.said(why)
                if (why === "")
                    editor.finished()
            }
        }
    }

    // Its items.
    Repeater {
        model: editor.items
        delegate: RowLayout {
            required property var modelData
            required property int index
            objectName: "myCardItem:" + index
            Layout.fillWidth: true
            // Its name on the card, changed in place (one undo step).
            TextField {
                objectName: "myCardItemLabel"
                Layout.fillWidth: true
                text: modelData.label
                maximumLength: 60
                font.pixelSize: Math.round(13 * Theme.textScale)
                Accessible.name: qsTr("Name of item %1").arg(index + 1)
                onEditingFinished: {
                    const name = text.trim()
                    if (name === "") {
                        text = modelData.label
                        return
                    }
                    if (name !== modelData.label)
                        editor.said(MyCards.updateItem(editor.cardId, index, Object.assign({}, modelData, { label: name })))
                }
            }
            Text {
                text: modelData.kind === "switch" ? qsTr("switch")
                    : modelData.kind === "shell" ? qsTr("shell")
                    : modelData.kind === "app" ? qsTr("app")
                    : String(modelData.target || "").startsWith("ms-settings:") ? qsTr("Settings")
                    : qsTr("opens")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.textScale)
            }
            ToolButton {
                text: "↑"
                enabled: index > 0
                onClicked: editor.said(MyCards.moveItem(editor.cardId, index, index - 1))
                Accessible.name: qsTr("Move %1 up").arg(modelData.label)
            }
            ToolButton {
                text: "↓"
                enabled: index < editor.items.length - 1
                onClicked: editor.said(MyCards.moveItem(editor.cardId, index, index + 1))
                Accessible.name: qsTr("Move %1 down").arg(modelData.label)
            }
            ToolButton {
                text: "✕"
                onClicked: editor.said(MyCards.removeItem(editor.cardId, index))
                Accessible.name: qsTr("Remove %1").arg(modelData.label)
            }
        }
    }
    Text {
        visible: (editor.info.left || 0) > 0
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Some items are not shown: they need a file, a folder or an address picked again on this computer.")
        color: Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(11 * Theme.textScale)
    }

    // Adding one.
    Text {
        text: qsTr("Add")
        color: Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(11 * Theme.textScale)
        font.weight: Font.DemiBold
    }
    RowLayout {
        Layout.fillWidth: true
        ComboBox {
            id: kind
            objectName: "myCardKind"
            Layout.preferredWidth: 130
            Accessible.name: qsTr("What to add")
            Accessible.description: displayText
            textRole: "label"
            valueRole: "kind"
            model: [
                { kind: "switch", label: qsTr("A switch") },
                { kind: "shell", label: qsTr("A shell action") },
                { kind: "app", label: qsTr("An app") },
                { kind: "file", label: qsTr("A file") },
                { kind: "folder", label: qsTr("A folder") },
                { kind: "web", label: qsTr("A web address") },
                { kind: "settings", label: qsTr("A Windows Settings page") }
            ]
            onActivated: editor.refreshChoices()
        }
        ComboBox {
            id: choice
            objectName: "myCardChoice"
            Accessible.name: kind.displayText
            Accessible.description: displayText
            visible: kind.currentValue === "switch" || kind.currentValue === "shell" || kind.currentValue === "app"
                     || kind.currentValue === "settings"
            Layout.fillWidth: true
            textRole: "label"
            model: kind.currentValue === "switch" ? editor.switchChoices
                 : kind.currentValue === "shell" ? editor.shellList
                 : kind.currentValue === "app" ? editor.appList
                 : kind.currentValue === "settings" ? editor.settingsChoices : []
        }
        TextField {
            id: address
            objectName: "myCardAddress"
            visible: kind.currentValue === "web"
            Layout.fillWidth: true
            placeholderText: "https://"
            inputMethodHints: Qt.ImhUrlCharactersOnly
        }
        Button {
            visible: kind.currentValue === "file" || kind.currentValue === "folder"
            Layout.fillWidth: true
            text: kind.currentValue === "file" ? qsTr("Pick a file…") : qsTr("Pick a folder…")
            onClicked: kind.currentValue === "file" ? fileDialog.open() : folderDialog.open()
        }
    }
    RowLayout {
        Layout.fillWidth: true
        TextField {
            id: label
            objectName: "myCardLabel"
            Layout.fillWidth: true
            maximumLength: 60
            placeholderText: qsTr("Its name on the card (optional)")
        }
        Button {
            objectName: "myCardAdd"
            visible: kind.currentValue !== "file" && kind.currentValue !== "folder"
            text: qsTr("Add")
            enabled: kind.currentValue === "web" ? address.text.length > 0 : choice.currentIndex >= 0
            onClicked: {
                const c = choice.model[choice.currentIndex]
                const name = label.text.trim()
                if (kind.currentValue === "switch")
                    editor.add({ kind: "switch", label: name || c.label, state: c.state })
                else if (kind.currentValue === "shell")
                    editor.add({ kind: "shell", label: name || c.label, action: c.action })
                else if (kind.currentValue === "app")
                    editor.add({ kind: "app", label: name || c.label, app: c.app })
                else if (kind.currentValue === "settings")
                    editor.add({ kind: "open", label: name || c.label, target: c.target })
                else
                    editor.add({ kind: "open", label: name || address.text, target: address.text.trim() })
                label.text = ""
                address.text = ""
            }
        }
    }

    // A local path from a dialog's file: URL.
    function picked(url) {
        let s = String(url)
        if (!s.startsWith("file:"))
            return
        s = s.replace(/^file:\/\//, "")                  // "/C:/…", "/home/…" or "server/share/…"
        s = s.startsWith("/") ? s.replace(/^\/([A-Za-z]:)/, "$1") : "//" + s
        const path = decodeURIComponent(s)
        const name = label.text.trim() || path.split(/[\\/]/).filter(s => s).pop() || path
        editor.add({ kind: "open", label: name, target: path })
        label.text = ""
    }
    FileDialog {
        id: fileDialog
        title: qsTr("Pick a file for the card")
        onAccepted: editor.picked(selectedFile)
    }
    FolderDialog {
        id: folderDialog
        title: qsTr("Pick a folder for the card")
        onAccepted: editor.picked(selectedFolder)
    }
}
