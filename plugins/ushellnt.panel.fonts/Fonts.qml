// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The fonts panel: every installed family (or only the fixed-pitch ones,
// for code), filtered as you type, a preview at three sizes, and buttons
// to make it the shell's interface font or its code font (kept in the
// layout, undoable like any edit; "Theme's" goes back). Inter and Symbols
// Nerd Font come with the shell (marked so in the list); the Store's build
// installs nothing into Windows - a font installed there shows up here too;
// the GitHub edition can install the two for this account, and remove them.
// Other fonts (a Nerd Font for code, say) are installed in Windows the
// usual way and show up here.
Rectangle {
    id: root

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

    property bool monoOnly: false
    property var families: Shell.fontFamilies(monoOnly)
    readonly property var bundled: Shell.bundledFonts()
    property string picked: Theme.fonts.ui || ""
    property string message: ""
    // Status lines (saved, refused, failed) are read out by Narrator as they change.
    onMessageChanged: if (message !== "") Accessible.announce(message)
    readonly property var shown: {
        const f = filter.text.trim().toLowerCase()
        return f ? families.filter(n => n.toLowerCase().indexOf(f) >= 0) : families
    }

    color: Theme.colors.background

    function use(role) {
        if (!Shell.setFont(role, picked))
            message = qsTr("The layout cannot be changed now (safe mode?).")
        else
            message = role === "ui" ? qsTr("%1 is now the interface font.").arg(picked) : qsTr("%1 is now the code font.").arg(picked)
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        Label {
            text: qsTr("Fonts")
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(20 * Theme.textScale)
            font.weight: Font.DemiBold
            color: Theme.colors.text
        }
        Label {
            objectName: "current"
            text: qsTr("Interface: %1 · Code: %2").arg(Theme.fonts.ui).arg(Theme.fonts.mono)
            color: Theme.colors.textSecondary
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10

                RowLayout {
                    TextField {
                        id: filter
                        objectName: "filter"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Filter fonts")
                        Accessible.name: placeholderText
                    }
                    CheckBox {
                        objectName: "monoOnly"
                        text: qsTr("Fixed width (for code)")
                        checked: root.monoOnly
                        onToggled: root.monoOnly = checked
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12

                    ListView {
                        id: list
                        objectName: "families"
                        Layout.preferredWidth: 280
                        Layout.fillHeight: true
                        clip: true
                        model: root.shown
                        delegate: ItemDelegate {
                            required property string modelData
                            width: ListView.view.width
                            highlighted: modelData === root.picked
                            Accessible.name: contentItem.text
                            Accessible.selectable: true
                            Accessible.selected: highlighted
                            contentItem: Label {
                                text: root.bundled.indexOf(modelData) >= 0 ? qsTr("%1 · comes with µShellNT").arg(modelData) : modelData
                                font.family: modelData
                                font.pixelSize: Math.round(14 * Theme.textScale)
                                color: Theme.colors.text
                                wrapMode: Text.Wrap
                            }
                            onClicked: root.picked = modelData
                        }
                        ScrollBar.vertical: ScrollBar {}
                    }

                    // The preview; it scrolls on a small screen or at a large text size.
                    ScrollView {
                        id: previewScroll
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        contentWidth: availableWidth
                        Keys.onPressed: (event) => previewInView.pageKey(event)
                        ColumnLayout {
                            width: previewScroll.availableWidth
                            spacing: 8
                            Label {
                                objectName: "pickedName"
                                text: root.picked
                                color: Theme.colors.textSecondary
                            }
                            TextArea {
                                id: sample
                                objectName: "sample"
                                Layout.fillWidth: true
                                Accessible.name: qsTr("Sample text in %1").arg(root.picked)
                                text: qsTr("Zażółć gęślą jaźń - The quick brown fox jumps over the lazy dog 0123456789")
                                font.family: root.picked
                                font.pixelSize: Math.round(22 * Theme.textScale)
                                wrapMode: TextEdit.Wrap
                                color: Theme.colors.text
                                background: null
                            }
                            Label {
                                Layout.fillWidth: true
                                text: sample.text
                                font.family: root.picked
                                font.pixelSize: Math.round(13 * Theme.textScale)
                                wrapMode: Text.Wrap
                                color: Theme.colors.text
                            }
                            Label {
                                Layout.fillWidth: true
                                text: "if (shell.ready) { return 0x2A; } // il1| O0 {}"
                                font.family: root.picked
                                font.pixelSize: Math.round(13 * Theme.textScale)
                                color: Theme.colors.textSecondary
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 6
                                Button {
                                    objectName: "useUi"
                                    text: qsTr("Use for the interface")
                                    highlighted: true
                                    enabled: root.picked.length > 0
                                    onClicked: root.use("ui")
                                }
                                Button {
                                    objectName: "useMono"
                                    text: qsTr("Use for code")
                                    enabled: root.picked.length > 0
                                    onClicked: root.use("mono")
                                }
                                Button {
                                    flat: true
                                    text: qsTr("Theme's fonts")
                                    onClicked: {
                                        Shell.setFont("ui", "")
                                        Shell.setFont("mono", "")
                                        root.message = qsTr("Back to the theme's fonts.")
                                    }
                                }
                            }
                            Label {
                                objectName: "message"
                                visible: root.message.length > 0
                                Layout.fillWidth: true
                                text: root.message
                                wrapMode: Text.Wrap
                                color: Theme.colors.textSecondary
                            }
                        }
                    }
                    // Beside the area (a ScrollView sizes itself by its one child).
                    FocusInView { id: previewInView; flickable: previewScroll.contentItem }
                }

                Label {
                    objectName: "bundledNote"
                    Layout.fillWidth: true
                    text: qsTr("Inter and Symbols Nerd Font come with µShellNT, for every app while it is installed. Fonts you install in Windows show up here too.")
                    wrapMode: Text.Wrap
                    color: Theme.colors.textSecondary
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
                // The GitHub edition only (core/common/edition.h, "fonts-install"):
                // the bundled fonts installed into Windows for this account, so
                // terminals and editors keep them after µShellNT is gone - and out
                // again. The Store's package cannot write there.
                RowLayout {
                    objectName: "installRow"
                    Layout.fillWidth: true
                    visible: Shell.editionAllows("fonts-install")
                    spacing: 8
                    property bool installed: Shell.bundledFontsInstalled()
                    Label {
                        objectName: "installNote"
                        Layout.fillWidth: true
                        text: parent.installed
                              ? qsTr("Inter and Symbols Nerd Font are installed in Windows for this account. Removing them takes out the two font files µShellNT copied and their entries in the registry; a font that was there before stays.")
                              : qsTr("Install Inter and Symbols Nerd Font in Windows for this account, so terminals and editors can use them too, also without µShellNT. This copies two font files into your fonts folder and adds their entries to the registry; it can be undone here.")
                        wrapMode: Text.Wrap
                        color: Theme.colors.textSecondary
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    Button {
                        objectName: "installFonts"
                        text: parent.installed ? qsTr("Remove from Windows") : qsTr("Install in Windows")
                        onClicked: {
                            const row = parent
                            const why = row.installed ? Shell.uninstallBundledFonts() : Shell.installBundledFonts()
                            row.installed = Shell.bundledFontsInstalled()
                            root.message = why !== "" ? why
                                         : row.installed ? qsTr("Installed in Windows: other apps can use them now.")
                                                         : qsTr("Removed from Windows.")
                        }
                    }
                }
        }
    }
}
