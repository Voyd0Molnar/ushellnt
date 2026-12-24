// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQml.Models
import UShellNT
import UShellNT.Theme

// What laptops without lights do not show (keyboard/1): "Caps" while Caps
// Lock is on; "Num off" when asked (showNumLock); the layout in use ("PL")
// when there is more than one - a click lists them to switch; and, from
// warnDays (14) before a domain password runs out, "Password: 5 days" - red
// from 3 - whose click opens the system's way to change it. Takes no room
// when there is nothing to say.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property var keyboard: Services.get("keyboard", 1)
    readonly property bool ready: keyboard !== null && keyboard.available
    readonly property bool caps: ready && keyboard.capsLock
    readonly property bool numOff: ready && settings.showNumLock === true && !keyboard.numLock
    readonly property var layouts: ready && keyboard.layouts ? keyboard.layouts : []
    readonly property var current: layouts.find(l => l.id === (ready ? keyboard.layout : "")) || null
    readonly property bool showLayout: layouts.length > 1
    readonly property int warnDays: settings.warnDays !== undefined ? settings.warnDays : 14
    readonly property int passwordDays: ready ? keyboard.passwordDays : -1
    readonly property bool showPassword: passwordDays >= 0 && passwordDays <= warnDays
    // keyboard/1.1: the last answer kept while no domain controller can be
    // asked (away from the office, no VPN) - said with its date. Undefined
    // against a 1.0 provider, invalid when asked just now.
    readonly property var passwordAsOf: ready && keyboard.passwordAsOf !== undefined ? keyboard.passwordAsOf : null
    readonly property bool passwordKept: passwordAsOf !== null && passwordAsOf instanceof Date && !isNaN(passwordAsOf.getTime())
    readonly property string passwordNote: {
        const domain = ready ? keyboard.domain : ""
        return passwordKept
            ? qsTr("The password of %1 runs out soon (as of %2, when the domain last answered) - click to change it")
                  .arg(domain).arg(passwordAsOf.toLocaleString(Qt.locale(), Locale.ShortFormat))
            : qsTr("The password of %1 runs out soon - click to change it").arg(domain)
    }

    readonly property bool shown: caps || numOff || showLayout || showPassword

    // Said on its tile by Narrator: every pill shown.
    readonly property string accessibleDescription: [
        caps ? qsTr("Caps Lock is on") : "",
        numOff ? qsTr("Num Lock is off") : "",
        showLayout && current ? qsTr("Keyboard layout: %1").arg(current.name) : "",
        showPassword ? (passwordDays === 0 ? qsTr("Password: today") : passwordDays === 1 ? qsTr("Password: 1 day")
                                           : qsTr("Password: %1 days").arg(passwordDays)) : ""
    ].filter(t => t !== "").join(", ")

    // Enter or Space on its tile: the layouts to switch to, else changing
    // the password that runs out; the keyboard back on the tile after.
    function keyboardActivate(tile) {
        if (showLayout) {
            const back = tile || null
            if (back)
                layoutMenu.closed.connect(function again() {
                    layoutMenu.closed.disconnect(again)
                    if (back.visible)
                        back.forceActiveFocus(Qt.PopupFocusReason)
                })
            layoutMenu.popup(layoutPill, 0, layoutPill.height)
        } else if (showPassword) {
            keyboard.changePassword()
        }
    }
    visible: shown
    implicitWidth: shown ? row.implicitWidth + 4 : 0
    implicitHeight: shown ? row.implicitHeight : 0

    component Pill: Rectangle {
        id: pill
        property alias text: label.text
        property color tone: Theme.colors.textSecondary
        property bool strong: false
        // Only a pill with something to do is a button to Narrator.
        property bool clickable: false
        property string description: ""
        signal clicked()
        Accessible.role: clickable ? Accessible.Button : Accessible.StaticText
        Accessible.name: label.text
        Accessible.description: description
        Accessible.onPressAction: if (clickable) pill.clicked()
        implicitWidth: label.implicitWidth + 12
        implicitHeight: root.compact ? 16 : 20
        radius: height / 2
        color: strong ? tone : "transparent"
        border.color: tone
        border.width: strong ? 0 : 1
        Text {
            id: label
            anchors.centerIn: parent
            color: pill.strong ? Theme.colors.background : pill.tone
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 10 : 11) * Theme.barTextScale)
            font.weight: Font.DemiBold
        }
        TapHandler { enabled: pill.clickable; onTapped: pill.clicked() }
    }

    Grid {
        id: row
        anchors.centerIn: parent
        flow: root.vertical ? Grid.TopToBottom : Grid.LeftToRight
        columns: root.vertical ? 1 : -1
        rows: root.vertical ? -1 : 1
        spacing: 4
        verticalItemAlignment: Grid.AlignVCenter
        horizontalItemAlignment: Grid.AlignHCenter

        Pill {
            objectName: "caps"
            visible: root.caps
            text: qsTr("Caps")
            tone: Theme.colors.accent
            strong: true
        }
        Pill {
            objectName: "numOff"
            visible: root.numOff
            text: qsTr("Num off")
        }
        Pill {
            id: layoutPill
            objectName: "layout"
            visible: root.showLayout
            text: root.current ? root.current.short : "?"
            tone: Theme.colors.text
            clickable: true
            description: root.current ? qsTr("Keyboard layout: %1").arg(root.current.name) : ""
            onClicked: layoutMenu.popup(layoutPill, 0, layoutPill.height)
            BarTip {
                visible: layoutHover.hovered && !layoutMenu.visible
                text: root.current ? root.current.name : ""
            }
            HoverHandler { id: layoutHover }
        }
        Pill {
            objectName: "password"
            visible: root.showPassword
            text: root.passwordDays === 0 ? qsTr("Password: today")
                  : root.passwordDays === 1 ? qsTr("Password: 1 day")
                  : qsTr("Password: %1 days").arg(root.passwordDays)
            tone: root.passwordDays <= 3 ? Theme.colors.error : Theme.colors.text
            strong: root.passwordDays <= 3
            clickable: true
            description: root.passwordNote
            onClicked: root.keyboard.changePassword()
            BarTip {
                visible: passwordHover.hovered
                text: root.passwordNote
            }
            HoverHandler { id: passwordHover }
        }
    }

    Menu {
        id: layoutMenu
        objectName: "layoutMenu"
        popupType: Popup.Window
        Instantiator {
            model: root.layouts
            delegate: MenuItem {
                required property var modelData
                objectName: "layout:" + modelData.id
                text: modelData.short + "  " + modelData.name
                checkable: true
                autoExclusive: true // a click on the current one leaves its tick
                checked: root.current !== null && root.current.id === modelData.id
                onTriggered: root.keyboard.switchTo(modelData.id)
            }
            onObjectAdded: (index, object) => layoutMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => layoutMenu.removeItem(object)
        }
    }
}
