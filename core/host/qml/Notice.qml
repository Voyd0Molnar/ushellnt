// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Layouts
import UShellNT.Theme

// One of the shell's own notifications (Notices, notices.cpp): a card with
// a mark for what it is - done, failed or just news - a title and a line or
// two. The host fills it in, places it and hides it again; a click puts it
// away at once. An offer (Notices::offer) has buttons under the text:
// actions [{ id, label }], the first one the accent; a button says which
// one with chosen(id). On an app's behalf (Notices::postFor) it carries the
// app's name and picture; they bring up the app itself (openApp(), when
// the host can).
Rectangle {
    id: notice
    objectName: "notice"

    signal dismissed()
    signal chosen(string id)
    signal openApp()

    property string title: ""
    property string body: ""
    property string kind: "info" // "done", "failed", "warning"
    property var actions: []
    // On an app's behalf: its name over the title, its picture as the mark.
    property string appName: ""
    property url iconUrl: ""
    property bool canOpenApp: false
    // What Narrator reads as the card's name ("App: title"), set by the
    // shell in one go after everything else (Notices::show): bound to
    // appName and title it changed twice for one card replacing another -
    // half the old card read out, then the new one. The same card again
    // (a repeat after a flood) changes nothing, so it is not read again;
    // cards kept during a flood never touch the card at all.
    property string spoken: ""

    // Narrator reads a toast as an alert: the app, the title, the text. It
    // never takes the keyboard (the notification centre is the keyboard's
    // way to it); its buttons can still be pressed from Narrator.
    Accessible.role: Accessible.AlertMessage
    Accessible.name: notice.spoken
    Accessible.description: notice.body

    implicitWidth: 340
    implicitHeight: Math.max(56, content.implicitHeight + 24)
    radius: Theme.metrics.radius !== undefined ? Theme.metrics.radius : 12
    color: Theme.colors.card
    border.color: Theme.colors.surfaceBorder
    border.width: 1

    // Slides in from the screen's right edge (the card sits in its top
    // right corner) as it fades in; at once with animations off.
    function appear() {
        if (Theme.reduceMotion) {
            fadeIn.stop()
            notice.opacity = 1
            slide.x = 0
        } else {
            notice.opacity = 0
            slide.x = 28
            fadeIn.restart()
        }
    }
    transform: Translate { id: slide }
    ParallelAnimation {
        id: fadeIn
        NumberAnimation {
            target: notice
            property: "opacity"
            to: 1
            duration: Theme.motion.fast !== undefined ? Theme.motion.fast : 120
        }
        NumberAnimation {
            target: slide
            property: "x"
            to: 0
            duration: Theme.motion.normal !== undefined ? Theme.motion.normal : 220
            easing.type: Easing.OutCubic
        }
    }

    RowLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 12
        spacing: 12

        Image {
            id: picture
            objectName: "noticePicture"
            visible: notice.iconUrl.toString() !== "" && status === Image.Ready
            Layout.preferredWidth: 26
            Layout.preferredHeight: 26
            Layout.alignment: Qt.AlignTop
            source: notice.iconUrl
            sourceSize: Qt.size(52, 52)
            fillMode: Image.PreserveAspectFit
            smooth: true
            // A MouseArea, so the card's own tap does not see it too.
            MouseArea {
                objectName: "noticePictureOpen"
                anchors.fill: parent
                enabled: notice.canOpenApp
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Open %1").arg(notice.appName)
                Accessible.ignored: !enabled
                Accessible.onPressAction: notice.openApp()
                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: notice.openApp()
            }
        }
        Rectangle {
            visible: !picture.visible
            Layout.preferredWidth: 26
            Layout.preferredHeight: 26
            Layout.alignment: Qt.AlignTop
            radius: 13
            color: notice.kind === "failed" ? Theme.colors.error
                 : notice.kind === "warning" ? Theme.colors.warning : Theme.colors.accent
            Text {
                anchors.centerIn: parent
                text: notice.kind === "failed" || notice.kind === "warning" ? "!" : notice.kind === "done" ? "✓" : "i"
                // Black on a light mark (an amber warning, a pale accent), else white.
                color: (0.2126 * parent.color.r + 0.7152 * parent.color.g + 0.0722 * parent.color.b) > 0.6 ? "black" : "white"
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(14 * Theme.textScale)
                font.bold: true
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Text {
                objectName: "noticeApp"
                Layout.fillWidth: true
                visible: text.length > 0
                text: notice.appName
                // An app's text is never markup: no links, no <img> fetching files.
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.textScale)
                font.underline: appHover.hovered && notice.canOpenApp
                HoverHandler { id: appHover }
                MouseArea {
                    objectName: "noticeAppOpen"
                    // Just the name, not the whole line.
                    width: Math.min(parent.width, parent.contentWidth)
                    height: parent.height
                    enabled: notice.canOpenApp
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: notice.openApp()
                }
            }
            Text {
                objectName: "noticeTitle"
                Layout.fillWidth: true
                text: notice.title
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(14 * Theme.textScale)
                font.bold: true
            }
            Text {
                objectName: "noticeBody"
                Layout.fillWidth: true
                visible: text.length > 0
                text: notice.body
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: 6
                visible: notice.actions.length > 0
                spacing: 6
                Repeater {
                    model: notice.actions
                    Rectangle {
                        required property var modelData
                        required property int index
                        objectName: "noticeAction:" + modelData.id
                        Accessible.role: Accessible.Button
                        Accessible.name: modelData.label
                        Accessible.onPressAction: notice.chosen(modelData.id)
                        implicitWidth: label.implicitWidth + 20
                        implicitHeight: label.implicitHeight + 10
                        radius: 6
                        color: index === 0 ? Theme.colors.accent
                               : hover.hovered ? Theme.colors.highlight : "transparent"
                        border.color: index === 0 ? Theme.colors.accent : Theme.colors.surfaceBorder
                        border.width: 1
                        Text {
                            id: label
                            anchors.centerIn: parent
                            text: modelData.label
                            textFormat: Text.PlainText
                            color: index === 0 ? (Theme.colors.onAccent !== undefined ? Theme.colors.onAccent : "white")
                                               : Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        HoverHandler {
                            id: hover
                        }
                        // A MouseArea takes the click: the card's own tap
                        // (put away, unanswered) does not see it.
                        MouseArea {
                            anchors.fill: parent
                            onClicked: notice.chosen(modelData.id)
                        }
                    }
                }
            }
        }
    }
    TapHandler {
        onTapped: notice.dismissed()
    }
}
