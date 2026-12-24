// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import "pages.js" as Pages

// A command plugin (kind "command"): the pages of Windows' Settings as
// palette entries - type "bluetooth" or "default apps", Enter opens the page.
// The pages are listed in pages.js. Nothing here goes online or is kept.
QtObject {
    id: settings

    property string pluginId // set by the palette

    readonly property var titles: ({
        "display": qsTr("Display"),
        "night-light": qsTr("Night light"),
        "sound": qsTr("Sound"),
        "volume-mixer": qsTr("Volume of each app"),
        "notifications": qsTr("Notifications"),
        "do-not-disturb": qsTr("Notifications and do not disturb"),
        "power": qsTr("Power and sleep"),
        "battery": qsTr("Battery"),
        "storage": qsTr("Storage"),
        "multitasking": qsTr("Multitasking"),
        "bluetooth": qsTr("Bluetooth and devices"),
        "printers": qsTr("Printers and scanners"),
        "mouse": qsTr("Mouse"),
        "touchpad": qsTr("Touchpad"),
        "typing": qsTr("Typing"),
        "network": qsTr("Network"),
        "wifi": qsTr("Wi-Fi"),
        "vpn": qsTr("VPN"),
        "proxy": qsTr("Proxy"),
        "background": qsTr("Background"),
        "colours": qsTr("Colours"),
        "lock-screen": qsTr("Lock screen"),
        "fonts": qsTr("Fonts"),
        "taskbar": qsTr("Taskbar"),
        "installed-apps": qsTr("Installed apps"),
        "default-apps": qsTr("Default apps"),
        "startup-apps": qsTr("Startup apps"),
        "account": qsTr("Your account"),
        "sign-in": qsTr("Sign-in options"),
        "date-time": qsTr("Date and time"),
        "language": qsTr("Language"),
        "text-size": qsTr("Text size"),
        "microphone-privacy": qsTr("Microphone privacy"),
        "camera-privacy": qsTr("Camera privacy"),
        "location-privacy": qsTr("Location privacy"),
        "windows-update": qsTr("Windows Update"),
        "recovery": qsTr("Recovery"),
        "about": qsTr("About this PC")
    })

    // The parts of Windows 11's Settings, by the names Windows gives them.
    readonly property var parts: ({
        "system": qsTr("System"),
        "devices": qsTr("Bluetooth & devices"),
        "network": qsTr("Network & internet"),
        "personalisation": qsTr("Personalisation"),
        "apps": qsTr("Apps"),
        "accounts": qsTr("Accounts"),
        "time": qsTr("Time & language"),
        "accessibility": qsTr("Accessibility"),
        "privacy": qsTr("Privacy & security"),
        "update": qsTr("Windows Update")
    })

    property var commands: Qt.platform.os === "windows" ? Pages.PAGES.map(page => ({
        id: page.id,
        title: settings.titles[page.id],
        subtitle: settings.parts[page.part],
        kind: qsTr("Windows' Settings"),
        keywords: page.keywords,
        // Under the apps: "sto" is the Store before it is Storage.
        boost: -25,
        run: () => Qt.openUrlExternally(page.uri)
    })) : []
}
