// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// Privacy indicators (privacy/1): a coloured pill for each of microphone
// (orange), camera (green) and location (purple) while an app uses it - the
// colours phones use - with the apps in the tooltip; a click lists them
// with when they started and a link to the system's privacy settings.
// Nothing in use: no room taken. Explorer's own microphone icon is not a
// tray icon, so with the Windows taskbar replaced this is where it goes.
// Settings: showNames (the app's name next to the pill).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property var privacy: Services.get("privacy", 1)
    readonly property bool ready: privacy !== null && privacy.available
    readonly property var rows: ready && privacy.inUse ? privacy.inUse : []
    readonly property var kinds: ["microphone", "camera", "location"].filter(k => rows.some(r => r.kind === k))
    readonly property bool shown: kinds.length > 0

    // The kinds' own colours; in high contrast the text colour (the glyphs tell them apart).
    readonly property var tones: Theme.highContrast ? ({ microphone: Theme.colors.text, camera: Theme.colors.text, location: Theme.colors.text }) : ({ microphone: "#ff9f0a", camera: "#30d158", location: "#bf5af2" })
    readonly property var titles: ({ microphone: qsTr("Microphone"), camera: qsTr("Camera"), location: qsTr("Location") })

    function appsOf(kind) {
        return rows.filter(r => r.kind === kind)
    }
    function namesOf(kind) {
        return appsOf(kind).map(r => r.appName || r.appId).join(", ")
    }
    readonly property string tip: kinds.map(k => titles[k] + ": " + namesOf(k)).join("\n")

    visible: shown
    implicitWidth: shown ? row.implicitWidth + 6 : 0
    implicitHeight: shown ? row.implicitHeight : 0

    Grid {
        id: row
        anchors.centerIn: parent
        flow: root.vertical ? Grid.TopToBottom : Grid.LeftToRight
        columns: root.vertical ? 1 : -1
        rows: root.vertical ? -1 : 1
        spacing: 4
        verticalItemAlignment: Grid.AlignVCenter
        horizontalItemAlignment: Grid.AlignHCenter

        Repeater {
            model: root.kinds
            delegate: Rectangle {
                id: pill
                required property string modelData
                objectName: "privacy:" + modelData
                readonly property bool named: root.settings.showNames === true && !root.vertical
                implicitWidth: (named ? glyph.width + nameText.implicitWidth + 14 : glyph.width + 10)
                implicitHeight: root.compact ? 16 : 20
                radius: height / 2
                color: root.tones[modelData]

                PrivacyGlyph {
                    id: glyph
                    kind: pill.modelData
                    color: "black"
                    width: root.compact ? 9 : 11
                    height: width
                    x: 5
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    id: nameText
                    visible: pill.named
                    anchors.left: glyph.right
                    anchors.leftMargin: 4
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.namesOf(pill.modelData)
                    color: "black"
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.barTextScale)
                    font.weight: Font.DemiBold
                }
            }
        }
    }

    HoverHandler { id: hover }
    function keyboardActivate(tile) { popup.opened ? popup.close() : popup.openNear(root, tile || true) }
    TapHandler { onTapped: popup.opened ? popup.close() : popup.openNear(root) }
    BarTip {
        visible: hover.hovered && !popup.opened && root.tip.length > 0
        text: root.tip
    }

    // Who uses what, since when; the system's settings for each.
    Popover {
        id: popup
        objectName: "privacyPopup"
        content: Component { ColumnLayout {
            spacing: 10
            Repeater {
                model: root.kinds
                delegate: ColumnLayout {
                    id: section
                    required property string modelData
                    spacing: 4
                    RowLayout {
                        spacing: 6
                        Rectangle {
                            Layout.preferredWidth: 18
                            Layout.preferredHeight: 18
                            radius: 9
                            color: root.tones[section.modelData]
                            PrivacyGlyph { anchors.centerIn: parent; width: 10; height: 10; kind: section.modelData; color: "black" }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: root.titles[section.modelData]
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            font.weight: Font.DemiBold
                        }
                        Button {
                            objectName: "settings:" + section.modelData
                            flat: true
                            text: qsTr("Settings")
                            visible: Shell.platform === "windows" // no common privacy page on Linux desktops
                            onClicked: {
                                root.privacy.openSettings(section.modelData)
                                popup.close()
                            }
                        }
                    }
                    Repeater {
                        model: root.appsOf(section.modelData)
                        delegate: RowLayout {
                            id: app
                            required property var modelData
                            objectName: "app:" + section.modelData + ":" + modelData.appName
                            spacing: 8
                            Layout.leftMargin: 24
                            Image {
                                Layout.preferredWidth: 18
                                Layout.preferredHeight: 18
                                visible: source.toString() !== ""
                                source: app.modelData.iconUrl
                                sourceSize: Qt.size(36, 36)
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                            }
                            Text {
                                Layout.preferredWidth: 200
                                text: app.modelData.appName || app.modelData.appId
                                elide: Text.ElideRight
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                            }
                            Text {
                                visible: app.modelData.since > 0
                                text: qsTr("since %1").arg(Qt.formatTime(new Date(app.modelData.since), "HH:mm"))
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                            }
                        }
                    }
                }
            }
        } }
    }
}
