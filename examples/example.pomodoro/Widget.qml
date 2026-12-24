// SPDX-License-Identifier: CC0-1.0

import QtQuick
import UShellNT
import UShellNT.Theme

// A focus timer: a round of work, then a short break, then work again until
// it is stopped. The bar shows the minutes left and a ring that empties; a
// click starts or stops it; the Control Center card (Card.qml) does the same.
//
// Widget and card share one record in the shell's state (Shell.state, file
// "example.pomodoro"): the phase and when it ends, so both show the same
// round, and a restart of the shell picks it up again. The tutorial in
// docs/tutorial-first-widget.md builds this widget step by step.
Item {
    id: root

    // Set by the shell from plugin.json's settings, per instance.
    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property int workMinutes: settings.workMinutes || 25
    readonly property int breakMinutes: settings.breakMinutes || 5

    // The shared record; stateRevision makes these bindings read it again
    // whenever anyone writes it.
    readonly property string phase: Shell.stateRevision >= 0 ? String(Shell.state("example.pomodoro", "phase", "")) : ""
    readonly property real endsAt: Shell.stateRevision >= 0 ? Number(Shell.state("example.pomodoro", "endsAt", "0")) : 0
    readonly property bool running: phase !== ""

    property real now: Date.now()
    readonly property int secondsLeft: running ? Math.max(0, Math.round((endsAt - now) / 1000)) : workMinutes * 60
    readonly property real total: (phase === "break" ? breakMinutes : workMinutes) * 60

    implicitWidth: compact ? 26 : Math.max(32, label.implicitWidth + ring.width + 10)
    implicitHeight: compact ? 22 : 28

    // The card cannot see this instance's settings: the durations go into
    // the shared record too.
    onWorkMinutesChanged: Shell.setState("example.pomodoro", "workMinutes", workMinutes)
    onBreakMinutesChanged: Shell.setState("example.pomodoro", "breakMinutes", breakMinutes)
    Component.onCompleted: {
        Shell.setState("example.pomodoro", "workMinutes", workMinutes)
        Shell.setState("example.pomodoro", "breakMinutes", breakMinutes)
    }

    function start() {
        Shell.setState("example.pomodoro", "phase", "work")
        Shell.setState("example.pomodoro", "endsAt", Date.now() + workMinutes * 60000)
    }
    function stop() {
        Shell.setState("example.pomodoro", "phase", "")
    }
    function toggle() {
        if (running)
            stop()
        else
            start()
    }
    // A round is over: the other one begins. Only one instance moves it on
    // (whichever sees it first); the others then read the new record.
    function next() {
        const toBreak = phase === "work"
        Shell.setState("example.pomodoro", "phase", toBreak ? "break" : "work")
        Shell.setState("example.pomodoro", "endsAt", Date.now() + (toBreak ? breakMinutes : workMinutes) * 60000)
        if (settings.sound !== false)
            Shell.playSound(toBreak ? "complete" : "bell")
    }

    // Once a second while it runs and someone can see it; nothing at all
    // while it is stopped or the screens are dark (Shell.unseen): the
    // record holds the end time, so nothing is lost by not ticking.
    Timer {
        interval: 1000
        repeat: true
        running: root.running && !Shell.unseen
        triggeredOnStart: true
        onTriggered: {
            root.now = Date.now()
            if (root.endsAt > 0 && root.now >= root.endsAt)
                root.next()
        }
    }
    Connections {
        target: Shell
        function onWoke() { root.now = Date.now() }
    }

    // The ring: full at the start of a round, empty at its end.
    Canvas {
        id: ring
        anchors.left: parent.left
        anchors.leftMargin: root.compact ? 4 : 2
        anchors.verticalCenter: parent.verticalCenter
        width: root.compact ? 16 : 18
        height: width
        readonly property real fraction: root.running && root.total > 0 ? root.secondsLeft / root.total : 1
        readonly property color fill: root.phase === "break" ? Theme.colors.success : Theme.colors.accent
        onFractionChanged: requestPaint()
        onFillChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const r = width / 2 - 1.5
            ctx.lineWidth = 2.5
            ctx.strokeStyle = Theme.colors.surfaceBorder
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, 0, 2 * Math.PI)
            ctx.stroke()
            ctx.strokeStyle = fill
            ctx.beginPath()
            ctx.arc(width / 2, height / 2, r, -Math.PI / 2, -Math.PI / 2 + 2 * Math.PI * fraction)
            ctx.stroke()
        }
    }

    Text {
        id: label
        visible: !root.compact
        anchors.left: ring.right
        anchors.leftMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        text: Math.ceil(root.secondsLeft / 60)
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(12 * Theme.barTextScale)
        font.features: { "tnum": 1 }
    }

    // What a screen reader says: what it is and how long is left.
    Accessible.role: Accessible.Button
    Accessible.name: !root.running ? qsTr("Pomodoro: stopped")
                     : root.phase === "work" ? qsTr("Pomodoro: %n minute(s) of work left", "", Math.ceil(root.secondsLeft / 60))
                     : qsTr("Pomodoro: %n minute(s) of break left", "", Math.ceil(root.secondsLeft / 60))
    Accessible.onPressAction: root.toggle()

    HoverHandler { cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: root.toggle() }
    // Enter or Space with the keyboard on the widget's tile: the same as a click.
    function keyboardActivate(tile) { root.toggle() }
}
