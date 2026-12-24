// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Control Center (docs/design/2026-12/4-control-center.svg): the cards
// plugins offer in their manifests ("cards"), one under the other - the
// tiles, sound, brightness, what is playing, the battery, notifications.
// A card with nothing to show now (no battery, nothing playing) says
// `empty` and is left out; a tile's chevron opens its page here (Do not
// disturb, Mode) with a way back. The footer: arranging the cards (every
// card with a switch to show it and buttons to move it; each change is one
// undo step in the layout's "controlCenter"; the user's own cards are
// added there too: MyCards, MyCard.qml, MyCardEditor.qml), µShellNT's
// Settings, and the power button (restart or quit the shell). Opened with
// Ctrl+Alt+Shift+Q, `ushellnt msg control` or the control widget on a bar,
// from which it drops ("drop": as tall as it is); kept between uses, so it
// opens at once.
//
// Keyboard: Tab goes from card to card (and into each), Esc goes back
// from a page or closes, Ctrl+Up / Ctrl+Down move the focused card while
// arranging.
Rectangle {
    id: root
    objectName: "controlCenter"

    property string pluginId
    property var settings: ({})

    property var all: ControlCenter.cards()
    readonly property var shown: all.filter(c => !c.hidden)
    property bool arranging: false
    property string message: ""

    // As tall as what it shows: the host fits the window to it ("drop").
    implicitHeight: column.implicitHeight + 2 * column.anchors.margins

    // A tile's page shown instead of the cards ("" when none): "dnd", "mode".
    property string page: ""
    readonly property var pages: ({ dnd: { title: qsTr("Do not disturb"), url: "DndPage.qml" },
                                    mode: { title: qsTr("Mode"), url: "ModePage.qml" } })
    // The power button pressed: the footer offers restart and quit.
    property bool leaving: false

    color: Theme.colors.background
    // As a popover (the theme's), its cards and tiles 4 less: inner never rounder than outer.
    radius: Theme.metrics.radiusSmall
    readonly property int innerRadius: Math.max(2, Theme.metrics.radiusSmall - 4)
    border.color: Theme.colors.surfaceBorder
    border.width: 1

    function refresh() { all = ControlCenter.cards() }
    // Called by the host when the kept window opens again.
    function reopened() {
        arranging = false
        editing = ""
        message = ""
        page = ""
        leaving = false
        refresh()
        list.forceActiveFocus()
        cardsView.contentItem.contentY = 0 // from the top, wherever it was left
    }
    function back() {
        if (page !== "") {
            page = ""
            list.forceActiveFocus()
        } else if (editing !== "") {
            editing = "" // back to arranging
        } else if (arranging) {
            arranging = false
        }
        message = ""
    }
    function said(reason) {
        message = reason === "" ? ""
                : reason === "locked" ? qsTr("The layout is locked: the order cannot change.")
                : reason === "readonly" ? qsTr("Nothing can be saved now (safe mode).")
                : reason === "kiosk" ? qsTr("Not in kiosk mode.")
                : reason === "invalid" ? qsTr("That cannot go on a card (or the card is full).")
                : qsTr("That card is gone.")
    }
    // The user's own card being edited ("" when none).
    property string editing: ""
    function addMyCard() {
        const answer = MyCards.addCard(qsTr("My card"))
        said(answer.reason)
        if (answer.reason === "")
            editing = answer.id
    }
    function setHidden(id, hidden) { said(ControlCenter.setHidden(id, hidden)) }
    function move(id, to) { said(ControlCenter.move(id, to)) }

    Connections {
        target: ControlCenter
        function onChanged() { root.refresh() }
    }

    Keys.onEscapePressed: {
        if (root.page !== "" || root.arranging || root.editing !== "")
            root.back()
        else
            Shell.closePanel(root.pluginId)
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 16
        spacing: 8

        // A page's or arranging's title, with the way back; the cards have none.
        RowLayout {
            objectName: "header"
            visible: root.page !== "" || root.arranging
            Layout.fillWidth: true
            spacing: 4
            ToolButton {
                objectName: "back"
                text: ""
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(15 * Theme.textScale)
                Accessible.name: qsTr("Back")
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: Accessible.name
                onClicked: root.back()
            }
            Text {
                Layout.fillWidth: true
                text: root.page !== "" ? root.pages[root.page].title
                    : root.editing !== "" ? qsTr("Edit my card") : qsTr("Arrange the cards")
                elide: Text.ElideRight
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(15 * Theme.textScale)
                font.weight: Font.DemiBold
            }
        }

        Text {
            objectName: "message"
            visible: root.message !== ""
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: root.message
            color: Theme.colors.warning
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }

        // The cards.
        ScrollView {
            id: cardsView
            objectName: "cardsScroll"
            visible: !root.arranging && root.page === ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: list.implicitHeight
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => cardsInView.pageKey(event)

            Column {
                id: list
                width: parent.width
                spacing: 8
                focus: true

                Repeater {
                    model: root.shown
                    delegate: FocusScope {
                        id: frame
                        required property var modelData
                        objectName: "card:" + modelData.id
                        // What the card says of itself: nothing to show now
                        // (`empty`), or drawn on the panel itself (`bare`).
                        readonly property var card: loader.item
                        readonly property bool empty: card !== null && card.empty === true
                        readonly property bool bare: card !== null && card.bare === true
                        visible: !empty
                        width: list.width
                        height: empty ? 0 : box.height
                        activeFocusOnTab: !empty
                        // The keyboard is in it. A click puts the focus there
                        // too, but asks for no ring: it stood round the card
                        // for as long as the panel was open.
                        readonly property var holder: activeFocus ? Window.activeFocusItem : null
                        readonly property bool ringed: holder !== null
                            && (holder.focusReason === undefined || holder.focusReason === Qt.TabFocusReason
                                || holder.focusReason === Qt.BacktabFocusReason || holder.focusReason === Qt.ShortcutFocusReason)
                        Accessible.role: Accessible.Grouping
                        Accessible.name: frame.modelData.name

                        Connections {
                            target: frame.card
                            ignoreUnknownSignals: true
                            function onOpenPage(page) { root.page = page }
                        }

                        Rectangle {
                            id: box
                            objectName: "cardBox"
                            width: parent.width
                            height: content.implicitHeight + 2 * content.y
                            radius: root.innerRadius
                            color: frame.bare ? "transparent" : Theme.colors.card
                            border.width: frame.ringed ? Theme.metrics.focusWidth : 0
                            border.color: Theme.colors.accent

                            ColumnLayout {
                                id: content
                                x: frame.bare ? 0 : 12
                                y: frame.bare ? 0 : 8
                                width: parent.width - 2 * x
                                spacing: 6
                                Loader {
                                    id: loader
                                    objectName: "cardLoader"
                                    Layout.fillWidth: true
                                    // The user's own cards are this panel's (MyCard.qml).
                                    source: frame.modelData.mine ? "" : frame.modelData.url
                                    focus: true
                                    Component.onCompleted: if (frame.modelData.mine)
                                        setSource(Qt.resolvedUrl("MyCard.qml"), { cardId: frame.modelData.cardId })
                                }
                                Text {
                                    visible: loader.status === Loader.Error
                                    text: qsTr("This card could not be loaded.")
                                    color: Theme.colors.error
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(12 * Theme.textScale)
                                }
                            }
                        }
                    }
                }

                Text {
                    objectName: "noCards"
                    visible: root.shown.length === 0
                    width: list.width
                    wrapMode: Text.WordWrap
                    text: root.all.length === 0 ? qsTr("No plugin offers a card.")
                                                : qsTr("Every card is hidden: Arrange the cards shows them again.")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
            }
        }

        // The keyboard's card or row kept in view, PageUp/PageDown paging
        // (beside the areas: a ScrollView sizes itself by its one child).
        FocusInView { id: cardsInView; flickable: cardsView.contentItem }
        FocusInView { id: editorInView; flickable: editorView.contentItem }
        FocusInView { id: arrangeInView; flickable: arrangeView.contentItem }
        FocusInView { id: pageInView; flickable: pageView.contentItem }

        // A tile's page.
        ScrollView {
            id: pageView
            objectName: "pageScroll"
            visible: root.page !== ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: pageLoader.implicitHeight
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => pageInView.pageKey(event)
            Loader {
                id: pageLoader
                width: parent.width
                focus: true
                source: root.page !== "" ? root.pages[root.page].url : ""
                onLoaded: if (root.page !== "") pageLoader.forceActiveFocus()
            }
        }

        // Editing one of the user's own cards.
        ScrollView {
            id: editorView
            visible: root.editing !== ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: editorLoader.implicitHeight
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => editorInView.pageKey(event)
            Loader {
                id: editorLoader
                width: parent.width
                active: root.editing !== ""
                sourceComponent: MyCardEditor {
                    width: editorLoader.width
                    cardId: root.editing
                    onSaid: reason => root.said(reason)
                    onFinished: root.editing = ""
                }
            }
        }

        // Arranging: every card, shown or not, with its place.
        ScrollView {
            id: arrangeView
            visible: root.arranging && root.editing === ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: arrangeList.implicitHeight
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => arrangeInView.pageKey(event)

            Column {
                id: arrangeList
                width: parent.width
                spacing: 4

                Repeater {
                    model: root.all
                    delegate: FocusScope {
                        id: row
                        required property var modelData
                        required property int index
                        objectName: "arrange:" + modelData.id
                        width: arrangeList.width
                        height: line.implicitHeight + 8
                        activeFocusOnTab: true
                        Accessible.role: Accessible.ListItem
                        Accessible.name: row.modelData.name
                        Keys.onPressed: event => {
                            if (!(event.modifiers & Qt.ControlModifier))
                                return
                            if (event.key === Qt.Key_Up && row.index > 0) {
                                root.move(row.modelData.id, row.index - 1)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Down && row.index < root.all.length - 1) {
                                root.move(row.modelData.id, row.index + 1)
                                event.accepted = true
                            }
                        }
                        Rectangle {
                            anchors.fill: parent
                            radius: 6
                            color: row.activeFocus ? Theme.colors.highlight : "transparent"
                        }
                        RowLayout {
                            id: line
                            x: 6
                            width: parent.width - 12
                            anchors.verticalCenter: parent.verticalCenter
                            CheckBox {
                                objectName: "shown"
                                focus: true
                                Accessible.name: qsTr("Show %1").arg(row.modelData.name)
                                checked: !row.modelData.hidden
                                onToggled: root.setHidden(row.modelData.id, !checked)
                            }
                            Text {
                                Layout.fillWidth: true
                                text: row.modelData.name
                                elide: Text.ElideRight
                                color: row.modelData.hidden ? Theme.colors.textSecondary : Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(13 * Theme.textScale)
                            }
                            ToolButton {
                                objectName: "edit"
                                visible: !!row.modelData.mine
                                text: qsTr("Edit")
                                onClicked: {
                                    root.message = ""
                                    root.editing = row.modelData.cardId
                                }
                            }
                            ToolButton {
                                objectName: "up"
                                text: "↑"
                                enabled: row.index > 0
                                onClicked: root.move(row.modelData.id, row.index - 1)
                                Accessible.name: qsTr("Move up")
                            }
                            ToolButton {
                                objectName: "down"
                                text: "↓"
                                enabled: row.index < root.all.length - 1
                                onClicked: root.move(row.modelData.id, row.index + 1)
                                Accessible.name: qsTr("Move down")
                            }
                        }
                    }
                }
                Button {
                    objectName: "arrangeDone"
                    text: qsTr("Done")
                    highlighted: true
                    onClicked: root.back()
                }
                Button {
                    objectName: "addMyCard"
                    text: qsTr("Add my own card")
                    enabled: !Shell.layoutLocked && !Shell.kiosk
                    onClicked: root.addMyCard()
                }
                Text {
                    width: arrangeList.width
                    wrapMode: Text.WordWrap
                    topPadding: 6
                    text: qsTr("Ctrl+Up and Ctrl+Down move the selected card. Each change can be undone.")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
            }
        }

        // The footer, small and quiet: arranging the cards, µShellNT's
        // Settings, and apart from them the power button. The power button
        // offers the way out, as in Start's right-click menu (never in kiosk
        // mode): the same as `ushellnt msg restart|quit`; while the shell
        // stands in for Windows' taskbar it says that the taskbar comes back.
        Rectangle {
            visible: footer.visible
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.colors.surfaceBorder
        }
        Text {
            objectName: "quitWarning"
            visible: footer.visible && root.leaving && Shell.replacesTaskbar
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.WordWrap
            text: qsTr("Windows' taskbar comes back.")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11.5 * Theme.textScale)
        }
        RowLayout {
            id: footer
            objectName: "footer"
            visible: !root.arranging && root.editing === "" && root.page === ""
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            spacing: 4

            Item { Layout.fillWidth: true }

            FooterButton {
                objectName: "arrange"
                visible: !root.leaving
                glyph: ""
                Accessible.name: qsTr("Arrange the cards")
                onClicked: {
                    root.message = ""
                    root.arranging = true
                }
            }
            FooterButton {
                objectName: "shellSettings"
                visible: !root.leaving && !Shell.kiosk
                glyph: ""
                Accessible.name: qsTr("µShellNT Settings")
                onClicked: {
                    Shell.openPanel("ushellnt.panel.settings")
                    Shell.closePanel(root.pluginId)
                }
            }
            Button {
                objectName: "restartShell"
                visible: root.leaving
                flat: true
                text: qsTr("Restart µShellNT")
                onClicked: Shell.restartShell()
            }
            Button {
                objectName: "quitShell"
                visible: root.leaving
                flat: true
                text: qsTr("Quit µShellNT")
                onClicked: {
                    root.leaving = false
                    Shell.quitShell()
                }
            }
            Rectangle {
                visible: !Shell.kiosk
                Layout.leftMargin: 4
                Layout.rightMargin: 4 // with the row's 4: 8 more before the power button
                implicitWidth: 1
                implicitHeight: 20
                color: Theme.colors.surfaceBorder
            }
            FooterButton {
                objectName: "power"
                visible: !Shell.kiosk
                glyph: ""
                down: root.leaving || pressed // pressed while the way out is offered
                Accessible.name: root.leaving ? qsTr("Cancel") : qsTr("Restart or quit µShellNT")
                onClicked: root.leaving = !root.leaving
            }
        }
    }

    // A footer icon: says what it is on hover, and to Narrator.
    component FooterButton: ToolButton {
        id: button
        property string glyph
        text: glyph
        implicitWidth: 32
        implicitHeight: 32
        font.family: Theme.fonts.ui // the glyphs fall back to the bundled Symbols Nerd Font
        font.pixelSize: Math.round(15 * Theme.textScale)
        ToolTip.visible: hovered
        ToolTip.delay: 400
        ToolTip.text: Accessible.name
    }
}
