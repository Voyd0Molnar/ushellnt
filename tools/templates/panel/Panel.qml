// SPDX-License-Identifier: @LICENSE@

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// @NAME@: a window the shell opens on demand - from the command palette,
// from a widget (Shell.openPanel("@ID@")) or from the command line
// (`ushellnt msg panel @ID@`). Made by `ushellnt new panel` - replace this
// comment with what the panel is for.
Rectangle {
    id: root

    // Set by the shell.
    property string pluginId
    property var settings: ({})

    color: Theme.colors.background

    // The keyboard: Tab goes from control to control, Esc closes the panel.
    Shortcut { sequence: "Escape"; onActivated: Shell.closePanel(root.pluginId) }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.metrics.padding * 2
        spacing: Theme.metrics.spacing

        Label {
            text: qsTr("@NAME@")
            color: Theme.colors.text
            font.family: Theme.fonts.display
            font.pixelSize: Math.round(22 * Theme.textScale)
            font.weight: Font.DemiBold
        }

        // The panel's content. The window never grows past what the bars
        // leave free on its monitor, and a large text size makes the content
        // taller: anything that may not fit scrolls. FocusInView keeps the
        // keyboard's control in view and pages with PageUp/PageDown; it
        // stands beside the ScrollView, which sizes itself by its one child.
        // A ListView or Flickable of your own takes the shell's slim
        // indicator instead: `ScrollIndicator.vertical: ScrollHint {}`.
        FocusInView { id: inView; flickable: area.contentItem }
        ScrollView {
            id: area
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            Keys.onPressed: (event) => inView.pageKey(event)

            ColumnLayout {
                width: area.availableWidth
                spacing: Theme.metrics.spacing

                Label {
                    Layout.fillWidth: true
                    text: qsTr("What this panel is for goes here.")
                    wrapMode: Text.Wrap
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                CheckBox {
                    id: example
                    // The first control takes the keyboard when the panel opens.
                    focus: true
                    text: qsTr("An example setting")
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                    checked: Shell.stateRevision >= 0 && String(Shell.state("@ID@", "example", "false")) === "true"
                    onToggled: Shell.setState("@ID@", "example", checked)
                    Accessible.name: qsTr("An example setting")
                }
            }
        }

        Button {
            Layout.alignment: Qt.AlignRight
            text: qsTr("Close")
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.textScale)
            Accessible.name: qsTr("Close @NAME@")
            onClicked: Shell.closePanel(root.pluginId)
        }
    }
}
