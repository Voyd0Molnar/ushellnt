// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The notification history (NotificationCenter): the shell's own notices
// and Windows' notifications, newest first, with a search and a rule per
// app (show, keep silent, hide). Reading Windows' notifications
// (UserNotificationListener) needs the Store package and the user's yes:
// until then one quiet line asks (or, refused, offers Windows' Settings),
// and its × puts the question away for good. With nothing in the history
// and nothing to ask the card is left out (`empty`); with only the
// question it is that line alone (`bare`). Opening the Control Center
// counts them as seen.
Item {
    id: card
    objectName: "notificationsCard"
    implicitHeight: column.implicitHeight

    // The question put away with its × (the shell's state, "controlcenter").
    property bool askDismissed: Shell.state("controlcenter", "notificationsAskDismissed", false) === true
                                || Shell.state("controlcenter", "notificationsAskDismissed", false) === "true"
    readonly property bool question: (access === "not-asked" || access === "denied") && !askDismissed
    readonly property bool empty: all.length === 0 && !question
    readonly property bool bare: all.length === 0

    readonly property string access: NotificationCenter.access
    property var all: NotificationCenter.history
    property string query: ""
    // Searched again whenever the history changes (it reads `all`).
    readonly property var found: {
        const items = all
        return query.trim() === "" ? items : NotificationCenter.search(query)
    }
    readonly property int shownMax: 30

    function when(date) {
        const d = new Date(date)
        const today = new Date()
        return d.toDateString() === today.toDateString() ? Qt.formatDateTime(d, "HH:mm")
                                                          : Qt.formatDateTime(d, "d MMM, HH:mm")
    }
    function noteText() {
        switch (access) {
        case "store-only":
            return qsTr("Windows' notifications are listed here in the µShellNT from the Microsoft Store: Windows lets only installed apps read them.")
        case "not-asked":
        case "denied":
            return "" // the question line says it
        case "unsupported":
            return qsTr("This system does not let µShellNT read its notifications.")
        default:
            return all.length === 0 ? qsTr("No notifications.") : ""
        }
    }

    // Looked at: Windows' list read now, and what is in it counts as seen.
    function look() {
        NotificationCenter.refresh()
        NotificationCenter.seen()
    }
    function seenNow() { NotificationCenter.seen() }
    // One that comes while the card is in view is seen as well: no badge for it.
    onAllChanged: {
        if (card.Window.window && card.Window.window.visible)
            Qt.callLater(card.seenNow)
    }
    Component.onCompleted: look()
    // The panel is kept: opening it again counts as looking.
    Connections {
        target: card.Window.window
        ignoreUnknownSignals: true
        function onVisibleChanged() {
            if (card.Window.window && card.Window.window.visible)
                card.look()
        }
    }

    ColumnLayout {
        id: column
        width: card.width
        spacing: 6

        Text {
            objectName: "notificationsNote"
            Layout.fillWidth: true
            visible: text !== ""
            wrapMode: Text.WordWrap
            text: card.noteText()
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        // One quiet line: the question, its one step, and × for "not now".
        Rectangle {
            objectName: "notificationsAsk"
            visible: card.question
            Layout.fillWidth: true
            implicitHeight: askRow.implicitHeight + 8
            radius: 10
            color: Qt.alpha(Theme.colors.warning, 0.16)
            RowLayout {
                id: askRow
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 4
                spacing: 2
                Text {
                    objectName: "askText"
                    Layout.fillWidth: true
                    text: card.access === "denied" ? qsTr("Reading Windows' notifications is off.")
                                                   : qsTr("Keep Windows' notifications here?")
                    elide: Text.ElideRight
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12.5 * Theme.textScale)
                }
                Button {
                    objectName: "askAccess"
                    visible: card.access === "not-asked"
                    flat: true
                    text: qsTr("Allow")
                    onClicked: NotificationCenter.requestAccess()
                }
                Button {
                    objectName: "openNotificationSettings"
                    visible: card.access === "denied"
                    flat: true
                    text: qsTr("Open Settings…")
                    onClicked: Shell.openSettingsPage("ms-settings:privacy-notifications")
                }
                ToolButton {
                    objectName: "dismissAsk"
                    text: "×"
                    Accessible.name: qsTr("Not now")
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: Accessible.name
                    onClicked: {
                        Shell.setState("controlcenter", "notificationsAskDismissed", true)
                        card.askDismissed = true
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: card.all.length > 0
            spacing: 6
            TextField {
                objectName: "notificationsSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search notifications")
                Accessible.name: placeholderText
                text: card.query
                onTextChanged: card.query = text
                Keys.onEscapePressed: event => {
                    if (text !== "") {
                        text = ""
                        event.accepted = true
                    } else {
                        event.accepted = false
                    }
                }
            }
            Button {
                objectName: "clearNotifications"
                flat: true
                text: qsTr("Clear")
                onClicked: NotificationCenter.clear()
            }
        }

        Text {
            objectName: "notificationsNoMatch"
            Layout.fillWidth: true
            visible: card.all.length > 0 && card.found.length === 0
            text: qsTr("Nothing matches.")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }

        // Each notification is a stop for Tab: a screen reader reads it
        // whole; Enter brings its app up, Delete takes it off the list,
        // Shift+F10 or the menu key opens the app's rule (Windows' ones).
        Repeater {
            objectName: "notificationsList"
            model: card.found.slice(0, card.shownMax)
            delegate: Rectangle {
                id: row
                required property var modelData
                objectName: "notification:" + modelData.id
                Layout.fillWidth: true
                implicitHeight: rowLayout.implicitHeight + 12
                radius: Theme.metrics.radiusSmall
                color: Theme.colors.card
                border.color: activeFocus ? Theme.colors.accent : Theme.colors.surfaceBorder
                border.width: activeFocus ? Theme.metrics.focusWidth : 1
                opacity: modelData.silent ? 0.75 : 1
                activeFocusOnTab: true
                Accessible.role: Accessible.ListItem
                Accessible.name: [row.modelData.appName, row.modelData.title, row.modelData.body, card.when(row.modelData.when)]
                    .filter(t => !!t).join(", ")
                Accessible.description: appName.opens && !Shell.kiosk ? qsTr("Enter opens the app") : ""
                Accessible.focusable: true
                Accessible.focused: activeFocus
                Keys.onPressed: event => {
                    const menuKey = event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && appName.opens && !Shell.kiosk)
                        NotificationCenter.openApp(row.modelData.appId)
                    else if (event.key === Qt.Key_Delete)
                        NotificationCenter.forget(row.modelData.id)
                    else if (menuKey && ruleButton.visible)
                        ruleMenu.popup(ruleButton, 0, ruleButton.height)
                    else
                        return
                    event.accepted = true
                }

                RowLayout {
                    id: rowLayout
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 8
                    Image {
                        // The logo Windows gave the notification.
                        readonly property url icon: row.modelData.iconUrl || ""
                        objectName: "notificationIcon"
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                        visible: String(icon) !== ""
                        source: icon
                        sourceSize: Qt.size(40, 40)
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                id: appName
                                Layout.fillWidth: true
                                // Not the shell's own: a click brings the app up.
                                readonly property bool opens: row.modelData.source === "windows"
                                                              || (row.modelData.appId || "ushellnt") !== "ushellnt"
                                text: row.modelData.appName
                                // An app's text is never markup: no links, no <img> fetching files.
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                                font.underline: opens && appNameHover.hovered
                                Accessible.role: opens ? Accessible.Link : Accessible.StaticText
                                HoverHandler { id: appNameHover }
                                MouseArea {
                                    objectName: "openApp"
                                    width: Math.min(parent.width, parent.contentWidth)
                                    height: parent.height
                                    enabled: appName.opens && !Shell.kiosk
                                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: NotificationCenter.openApp(row.modelData.appId)
                                }
                            }
                            Text {
                                text: card.when(row.modelData.when)
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                            }
                        }
                        Text {
                            objectName: "title"
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: row.modelData.title
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            font.weight: Font.DemiBold
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: text !== ""
                            objectName: "body"
                            text: row.modelData.body
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            maximumLineCount: 4
                            elide: Text.ElideRight
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                    }
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        spacing: 0
                        ToolButton {
                            objectName: "forget"
                            text: "×"
                            Accessible.name: qsTr("Remove from the list")
                            ToolTip.visible: hovered
                            ToolTip.text: Accessible.name
                            onClicked: NotificationCenter.forget(row.modelData.id)
                        }
                        ToolButton {
                            id: ruleButton
                            objectName: "appRule"
                            visible: row.modelData.source === "windows"
                            text: "⋯"
                            Accessible.name: qsTr("Notifications from %1").arg(row.modelData.appName)
                            ToolTip.visible: hovered
                            ToolTip.text: Accessible.name
                            // At the button (Space opens it from the keyboard too), not at the pointer.
                            onClicked: ruleMenu.popup(ruleButton, 0, ruleButton.height)
                            Menu {
                                id: ruleMenu
                                MenuItem {
                                    objectName: "ruleShow"
                                    text: qsTr("Show")
                                    onTriggered: NotificationCenter.setRule(row.modelData.appId, "show")
                                }
                                MenuItem {
                                    objectName: "ruleSilent"
                                    text: qsTr("Keep silently")
                                    onTriggered: NotificationCenter.setRule(row.modelData.appId, "silent")
                                }
                                MenuItem {
                                    objectName: "ruleHide"
                                    text: qsTr("Hide this app's")
                                    onTriggered: NotificationCenter.setRule(row.modelData.appId, "hide")
                                }
                            }
                        }
                    }
                }
            }
        }
        Text {
            objectName: "notificationsMore"
            Layout.fillWidth: true
            visible: card.found.length > card.shownMax
            text: qsTr("%n more - search to find them", "", card.found.length - card.shownMax)
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.textScale)
        }
    }
}
