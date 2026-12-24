// SPDX-License-Identifier: CC0-1.0

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Pomodoro card in the Control Center: what round it is, the time left,
// and one button to start or stop. It reads and writes the same record as
// the widget (Widget.qml); the widget moves the rounds on, so the card only
// shows them - with no widget on any bar, a round simply ends at zero.
Item {
    id: card

    readonly property string phase: Shell.stateRevision >= 0 ? String(Shell.state("example.pomodoro", "phase", "")) : ""
    readonly property real endsAt: Shell.stateRevision >= 0 ? Number(Shell.state("example.pomodoro", "endsAt", "0")) : 0
    readonly property int workMinutes: Shell.stateRevision >= 0 ? Number(Shell.state("example.pomodoro", "workMinutes", "25")) : 25
    readonly property bool running: phase !== ""

    property real now: Date.now()
    readonly property int secondsLeft: running ? Math.max(0, Math.round((endsAt - now) / 1000)) : workMinutes * 60

    // The panel gives the card its width; the card sets its own height.
    implicitHeight: row.implicitHeight

    Timer {
        interval: 1000
        repeat: true
        running: card.running && card.visible && !Shell.unseen
        triggeredOnStart: true
        onTriggered: card.now = Date.now()
    }

    function clock(seconds) {
        const m = Math.floor(seconds / 60)
        const s = seconds % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }

    RowLayout {
        id: row
        width: card.width
        spacing: Theme.metrics.spacing

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                Layout.fillWidth: true
                text: !card.running ? qsTr("Ready to focus")
                      : card.phase === "work" ? qsTr("Working") : qsTr("On a break")
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                text: card.clock(card.secondsLeft)
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
                font.features: { "tnum": 1 }
            }
        }
        Button {
            focus: true
            text: card.running ? qsTr("Stop") : qsTr("Start")
            Accessible.name: card.running ? qsTr("Stop the Pomodoro timer") : qsTr("Start the Pomodoro timer")
            onClicked: {
                if (card.running) {
                    Shell.setState("example.pomodoro", "phase", "")
                } else {
                    Shell.setState("example.pomodoro", "phase", "work")
                    Shell.setState("example.pomodoro", "endsAt", Date.now() + card.workMinutes * 60000)
                }
            }
        }
    }
}
