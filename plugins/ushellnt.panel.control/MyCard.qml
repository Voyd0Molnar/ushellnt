// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// One of the user's own cards (MyCards, the layout's "myCards"): its
// switches and buttons, one under the other in a flow. What each does
// comes from a closed list - a mode, the terminal's colours, the layout's
// lock, following Windows' text size, one of the shell's own commands, an
// app, a file, a folder, a web address or a page of Windows' Settings the
// user picked. Tab reaches the card's buttons, the arrow keys move between
// them; what happened is read out (Accessible.announce).
Item {
    id: card
    objectName: "myCard:" + cardId
    implicitHeight: column.implicitHeight

    property string cardId
    property var info: MyCards.card(cardId)
    readonly property var items: info && info.items ? info.items : []
    property string message: ""
    onMessageChanged: if (message !== "") Accessible.announce(message)

    // windows/1 starts an app the way the dock does.
    readonly property var win: Services.get("windows", 1, [], card)
    // An app button's picture: the app's own from the pinned apps (apps/1,
    // no "installed" asked: cheap), else none.
    readonly property var appsService: Services.get("apps", 1, [], card)
    property var ownIcons: ({})
    Instantiator {
        model: card.appsService ? card.appsService.pinned : null
        delegate: QtObject {
            required property var appId
            required property var iconUrl
        }
        onObjectAdded: (index, object) => {
            const icons = Object.assign({}, card.ownIcons)
            icons[object.appId] = String(object.iconUrl || "")
            card.ownIcons = icons
        }
    }
    function appIcon(appId) {
        return appId ? ownIcons[appId] || "" : ""
    }

    Connections {
        target: MyCards
        function onChanged() { card.info = MyCards.card(card.cardId) }
    }

    function isOn(state) {
        if (state.startsWith("mode:"))
            return Shell.mode === state.slice(5)
        if (state === "layoutLock")
            return Shell.layoutLocked
        if (state === "followTextScale")
            return !!card.info && MyCards.followsTextScale()
        return false
    }
    function setOn(state, on) {
        let done = false
        if (state.startsWith("mode:"))
            done = Shell.setMode(on ? state.slice(5) : "")
        else if (state === "layoutLock")
            done = Shell.setLayoutLocked(on)
        else if (state === "followTextScale")
            done = Shell.setTweak(null, "look/followTextScale", on)
        message = done ? "" : qsTr("That could not be changed now.")
    }
    // What an item does, for a screen reader (its label is its name).
    function kindText(entry) {
        if (entry.kind === "switch")
            return qsTr("switch")
        if (entry.kind === "app")
            return qsTr("starts an app")
        if (entry.kind === "open")
            return String(entry.target || "").startsWith("ms-settings:") ? qsTr("opens Windows' Settings")
                 : String(entry.target || "").startsWith("http") ? qsTr("opens a web page") : qsTr("opens a file or folder")
        return qsTr("shell action")
    }
    // The arrow keys between the card's buttons, in the flow's order.
    function step(from, by) {
        const next = itemsRepeater.itemAt(from + by)
        if (next && next.item)
            next.item.forceActiveFocus(Qt.TabFocusReason)
    }

    function run(item) {
        message = ""
        if (item.kind === "shell") {
            const answer = Shell.command(item.action)
            if (!answer.ok)
                message = String(answer.output || qsTr("That did not work."))
        } else if (item.kind === "app") {
            if (card.win)
                card.win.launch(item.app)
            else
                message = qsTr("Apps cannot be started now.")
        } else if (item.kind === "open") {
            const why = MyCards.open(item.target)
            message = why === "" ? ""
                    : why === "kiosk" ? qsTr("Not in kiosk mode.")
                    : String(item.target).startsWith("ms-settings:") ? qsTr("Windows' Settings did not open that page.")
                    : qsTr("It could not be opened - is it still there?")
        }
    }

    ColumnLayout {
        id: column
        width: card.width
        spacing: 6

        Flow {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                id: itemsRepeater
                model: card.items
                delegate: Loader {
                    required property var modelData
                    required property int index
                    sourceComponent: modelData.kind === "switch" ? switchItem : buttonItem
                    onLoaded: {
                        item.entry = modelData
                        item.position = index
                        item.objectName = "myItem:" + index
                    }
                }
            }
        }
        Text {
            visible: card.items.length === 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Nothing here yet: Arrange, then Edit, adds switches and buttons.")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        Text {
            // Items a shared layout brought without their file, folder or
            // address, or a hand-edited file's: the editor says how to fix it.
            objectName: "myCardLeft"
            visible: (card.info && card.info.left || 0) > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("%n item(s) not shown - Edit says why.", "", card.info ? card.info.left || 0 : 0)
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.textScale)
        }
        Text {
            objectName: "myCardMessage"
            visible: card.message !== ""
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: card.message
            color: Theme.colors.warning
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
    }

    Component {
        id: switchItem
        Button {
            property var entry: ({})
            property int position: 0
            text: entry.label || ""
            Accessible.name: text
            Accessible.description: card.kindText(entry)
            Keys.onRightPressed: card.step(position, 1)
            Keys.onDownPressed: card.step(position, 1)
            Keys.onLeftPressed: card.step(position, -1)
            Keys.onUpPressed: card.step(position, -1)
            checkable: true
            checked: card.isOn(entry.state || "")
            onClicked: {
                card.setOn(entry.state, !card.isOn(entry.state))
                checked = Qt.binding(() => card.isOn(entry.state || ""))
            }
            Accessible.role: Accessible.CheckBox
        }
    }
    Component {
        id: buttonItem
        Button {
            property var entry: ({})
            property int position: 0
            text: entry.label || ""
            Accessible.name: text
            Accessible.description: card.kindText(entry)
            Keys.onRightPressed: card.step(position, 1)
            Keys.onDownPressed: card.step(position, 1)
            Keys.onLeftPressed: card.step(position, -1)
            Keys.onUpPressed: card.step(position, -1)
            // Apps in their own colours, not tinted like the text.
            icon.source: entry.kind === "app" ? card.appIcon(entry.app) : ""
            icon.color: "transparent"
            icon.width: 18
            icon.height: 18
            onClicked: card.run(entry)
        }
    }
}
