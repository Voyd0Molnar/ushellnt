// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// Kiosk mode set-up: the apps allowed (pinned, running and installed ones,
// searchable; in the order they were ticked), the administrator's code
// twice, a reset at an hour and/or after idle minutes - and, above the
// button, what kiosk mode cannot enforce on this PC (Windows' own
// restrictions are IT's, by Group Policy or Intune; the GitHub edition can
// also set them itself, "policies"). "Turn on" locks the desktop at once;
// Ctrl+Alt+Shift+K and the code leave it.
Rectangle {
    id: root
    // The code's labels and fields side by side, and the button with room
    // for its message: Panels::fit makes the panel that wide (up to what its
    // monitor leaves free) when a large text size asks for more.
    implicitWidth: Math.max(codeGrid.implicitWidth, turnOnButton.implicitWidth + 200) + 40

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

    readonly property var apps: Services.get("apps", 1, ["installed"], root)
    readonly property var win: Services.get("windows", 1)
    property var candidates: []   // [{ appId, name, iconUrl, running }], by name
    property var chosen: []       // appIds, in the order they were ticked
    property string message: ""
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: if (message !== "") Accessible.announce(message)
    readonly property var limits: Shell.languageRevision >= 0 ? Shell.kioskLimits() : []

    color: Theme.colors.background

    // The fields, the list, the spin box and the check box take the
    // theme's colours here, not the style's light ones: the application
    // palette the host sets (Host::syncControls) did not reach them on
    // Qt 6.8 - the dark kiosk page stayed 18% white (tst_windowlook, VM
    // runs 23 and 24).
    palette.window: Theme.colors.background
    palette.base: Theme.colors.card
    palette.alternateBase: Theme.colors.card
    palette.button: Theme.colors.card
    palette.text: Theme.colors.text
    palette.windowText: Theme.colors.text
    palette.buttonText: Theme.colors.text
    palette.placeholderText: Theme.colors.textSecondary
    palette.mid: Theme.colors.surfaceBorder
    palette.midlight: Theme.colors.surfaceBorder
    palette.highlight: Theme.colors.accent

    function rebuild() {
        const byId = {}
        const add = (src, running) => {
            for (let i = 0; i < src.count; ++i) {
                const o = src.objectAt(i)
                if (!o || !o.appId)
                    continue
                const had = byId[o.appId]
                byId[o.appId] = { appId: o.appId, name: (had && had.name) || o.name || o.appId,
                                  iconUrl: (had && had.iconUrl) || o.iconUrl || "", running: (had && had.running) || running }
            }
        }
        add(pinSource, false)
        add(installedSource, false)
        add(windowSource, true)
        const next = Object.values(byId).sort((a, b) => a.name.localeCompare(b.name))
        // Only when it changed: a new list starts at its top again and
        // drops a click under way.
        if (JSON.stringify(next) !== JSON.stringify(candidates))
            candidates = next
    }
    function toggle(appId, on) {
        const rest = chosen.filter(a => a !== appId)
        if (on)
            rest.push(appId)
        chosen = rest
    }
    function turnOn() {
        if (code.text !== again.text) {
            message = qsTr("The two codes are not the same.")
            return
        }
        const why = Shell.turnOnKiosk(chosen, code.text, {
            resetAt: resetAt.text.trim(),
            resetAfterIdle: idle.value * 60,
            policies: policies.visible && policies.checked
        })
        message = why === "" ? qsTr("Kiosk mode is on.") : why
    }

    Instantiator {
        id: pinSource
        model: root.apps ? root.apps.pinned : null
        delegate: QtObject {
            required property var appId
            required property var name
            required property var iconUrl
            // A replica's rows arrive empty and fill in later: listed again then.
            readonly property var signature: [appId, name, iconUrl]
            onSignatureChanged: Qt.callLater(root.rebuild)
        }
        onObjectAdded: Qt.callLater(root.rebuild)
        onObjectRemoved: Qt.callLater(root.rebuild)
    }
    Instantiator {
        id: installedSource
        model: root.apps ? root.apps.installed : null
        delegate: QtObject {
            required property var appId
            required property var name
            required property var iconUrl
            // A replica's rows arrive empty and fill in later: listed again then.
            readonly property var signature: [appId, name, iconUrl]
            onSignatureChanged: Qt.callLater(root.rebuild)
        }
        onObjectAdded: Qt.callLater(root.rebuild)
        onObjectRemoved: Qt.callLater(root.rebuild)
    }
    Instantiator {
        id: windowSource
        model: root.win ? root.win.windows : null
        delegate: QtObject {
            required property var appId
            required property var appName
            required property var iconUrl
            readonly property var name: appName
            readonly property var signature: [appId, name, iconUrl]
            onSignatureChanged: Qt.callLater(root.rebuild)
        }
        onObjectAdded: Qt.callLater(root.rebuild)
        onObjectRemoved: Qt.callLater(root.rebuild)
    }

    // The whole page scrolls when it does not fit (a small screen, a large
    // text size): the list keeps 120 px and the code and the limits stay
    // reachable below it; when it fits, the list takes the rest. The
    // keyboard's item kept in view (FocusInView beside it: a ScrollView
    // sizes itself by its one child), PageUp/PageDown paging.
    FocusInView { id: pageInView; flickable: pageScroll.contentItem }
    ScrollView {
        id: pageScroll
        objectName: "pageScroll"
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: footer.top
                  margins: 20; bottomMargin: 12 }
        contentWidth: availableWidth
        clip: true
        Keys.onPressed: (event) => pageInView.pageKey(event)

        ColumnLayout {
            width: pageScroll.availableWidth
            height: Math.max(pageScroll.availableHeight, implicitHeight)
            spacing: 12

            Text {
                text: qsTr("Kiosk mode")
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(22 * Theme.textScale)
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("For a shop, a reception desk, a classroom or a production line: only the apps you choose, started again when they close; no settings, no menus, no Start. Leaving it needs your code (Ctrl+Alt+Shift+K).")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
            }

            // The apps.
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("Allowed apps")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(14 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    objectName: "chosenText"
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideLeft
                    text: root.chosen.length === 0 ? qsTr("none yet") : root.chosen.map(id => {
                        const c = root.candidates.find(x => x.appId === id)
                        return c ? c.name : id
                    }).join(" · ")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
            }
            TextField {
                id: search
                objectName: "search"
                Layout.fillWidth: true
                placeholderText: qsTr("Search the apps")
                Accessible.name: placeholderText
            }
            ListView {
                id: list
                objectName: "appList"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 120
                clip: true
                model: root.candidates.filter(c => search.text === ""
                                              || c.name.toLowerCase().indexOf(search.text.toLowerCase()) >= 0
                                              || c.appId.toLowerCase().indexOf(search.text.toLowerCase()) >= 0)
                ScrollBar.vertical: ScrollBar {}
                delegate: CheckDelegate {
                    required property var modelData
                    objectName: "allow:" + modelData.appId
                    width: ListView.view.width
                    text: modelData.name + (modelData.running ? "  ·  " + qsTr("running") : "")
                    checked: root.chosen.indexOf(modelData.appId) >= 0
                    onToggled: root.toggle(modelData.appId, checked)
                }
            }

            // The code.
            GridLayout {
                id: codeGrid
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                rowSpacing: 8
                Text {
                    text: qsTr("Administrator's code")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                TextField {
                    id: code
                    objectName: "code"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Administrator's code")
                    echoMode: TextInput.Password
                    placeholderText: qsTr("4 characters or more")
                }
                Text {
                    text: qsTr("The code again")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                TextField {
                    id: again
                    objectName: "again"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("The code again")
                    echoMode: TextInput.Password
                }
                Text {
                    text: qsTr("Reset every day at")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                TextField {
                    id: resetAt
                    objectName: "resetAt"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Reset every day at")
                    placeholderText: qsTr("HH:mm, e.g. 03:00 - empty: never")
                }
                Text {
                    text: qsTr("Reset after idle minutes")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                SpinBox {
                    id: idle
                    objectName: "idle"
                    Accessible.name: qsTr("Reset after idle minutes")
                    from: 0
                    to: 24 * 60
                    editable: true
                    // 0: never. Windows only (the time since the last input).
                    // Tab lands on the field inside: its name there too, as
                    // in SettingsForm.qml.
                    Binding {
                        target: idle.contentItem
                        property: "Accessible.name"
                        value: idle.Accessible.name
                    }
                }
            }
            // The GitHub edition only (core/common/edition.h, "kiosk-policies"):
            // kiosk mode switches Windows' own tools off for this account itself
            // and puts them back when it ends. The Store's build leaves that to
            // IT (Group Policy or Intune).
            CheckBox {
                id: policies
                objectName: "policies"
                Layout.fillWidth: true
                visible: Shell.editionAllows("kiosk-policies")
                text: qsTr("Also switch off Task Manager, the Run box and Control Panel for this account")
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Kiosk mode writes Windows' per-user policies (DisableTaskMgr, NoRun, NoControlPanel) and puts back what was there when it ends. Explorer may need a sign-out to follow.")
            }
            // What it cannot do here.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: limitsText.implicitHeight + 16
                radius: Theme.metrics.radiusSmall
                color: Theme.colors.card
                border.color: Theme.colors.surfaceBorder
                Text {
                    id: limitsText
                    objectName: "limits"
                    anchors.fill: parent
                    anchors.margins: 8
                    wrapMode: Text.WordWrap
                    text: root.limits.join("\n")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
            }
        }
    }

    // The button and what it said stay in sight below the page: a page
    // that scrolls (a low screen, a large text size) hid both.
    RowLayout {
        id: footer
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 20 }
        Text {
            Layout.fillWidth: true
            objectName: "message"
            wrapMode: Text.WordWrap
            text: root.message
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.textScale)
        }
        Button {
            id: turnOnButton
            objectName: "turnOn"
            text: qsTr("Turn kiosk mode on")
            highlighted: true
            enabled: root.chosen.length > 0 && code.text.length >= 4 && !Shell.kiosk
            onClicked: root.turnOn()
        }
    }
}
