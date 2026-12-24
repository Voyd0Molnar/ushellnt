// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT.Theme

// A surface in an ordinary window (mode "window", the widget sandbox): the
// surface plugin on its edge of a backdrop that runs from black to white -
// the two wallpapers text on glass has to stay readable over.
Rectangle {
    id: frame

    property url surfaceUrl
    property string edge: "bottom"
    property string screenName
    property var settings: ({})

    readonly property bool vertical: edge === "left" || edge === "right"
    readonly property int thickness: surface.item && surface.item.thickness ? surface.item.thickness : 72

    implicitWidth: vertical ? thickness + 260 : 760
    implicitHeight: vertical ? 620 : thickness + 170

    gradient: Gradient {
        orientation: frame.vertical ? Gradient.Vertical : Gradient.Horizontal
        GradientStop { position: 0; color: "#000000" }
        GradientStop { position: 0.5; color: "#5b7aa6" }
        GradientStop { position: 1; color: "#ffffff" }
    }

    Rectangle {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        width: hint.implicitWidth + 20
        height: hint.implicitHeight + 10
        radius: height / 2
        color: Theme.colors.card
        Text {
            id: hint
            anchors.centerIn: parent
            text: qsTr("Sandbox: saving a file reloads it")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.barTextScale)
        }
    }

    Loader {
        id: surface
        source: frame.surfaceUrl
        width: frame.vertical ? frame.thickness : frame.width
        height: frame.vertical ? frame.height : frame.thickness
        x: frame.edge === "right" ? frame.width - width : 0
        y: frame.edge === "bottom" ? frame.height - height : 0
        onLoaded: {
            const given = { edge: frame.edge, screenName: frame.screenName, settings: frame.settings }
            for (const key in given)
                if (key in item)
                    item[key] = given[key]
        }
    }
}
