// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import UShellNT.Theme

// The menu bar: a slim glass strip along the top of the screen with three
// slots - start on the left, center in the middle, end on the right. Its
// widgets are told they are `compact`: one line of text, small icons.
// "floating" lifts it off the edge as a rounded bar with a gap around it.
// Widgets that do not fit go into a » menu (see WidgetSlot).
//
// Settings (the bar's settings page): height S/M/L or exact in pixels, the
// icon size, floating, the mouse wheel anywhere on the bar turning the
// volume, the environment tag's tint.
Item {
    id: bar

    // Set by the core.
    property string edge: "top"
    property string screenName
    property var settings: ({})

    readonly property bool floating: settings.floating === true
    // An exact height wins over the size; larger icons make the strip grow.
    readonly property int sized: ({ s: 26, m: 30, l: 36 })[settings.size || "m"] || 30
    // Windows' text size (Theme.barTextScale, kept to 1.5 on the bars) makes
    // the strip grow by the text's share of it, so the clock still fits:
    // 30 px at "m" become 45 at 1.5. Icons keep their size.
    readonly property int textGrowth: Math.round(sized * (Theme.barTextScale - 1))
    readonly property int strip: (settings.height > 0 ? Math.max(20, Math.min(64, settings.height))
                                  : iconPixels > 0 ? Math.max(sized, iconPixels + 10) : sized) + textGrowth
    // Icons in pixels (0: the widgets' own small size), never past the strip.
    readonly property int iconPixels: settings.iconSize > 0
                                      ? Math.max(12, Math.min(settings.iconSize, settings.height > 0 ? strip - 8 : 48)) : 0
    readonly property int gap: floating ? 6 : 0

    // How much of the edge the core reserves for us.
    property int thickness: strip + 2 * gap

    // settings.wheelVolume: the mouse wheel anywhere on the bar turns the
    // volume, wheelStep percent a notch; a widget that uses the wheel itself
    // takes it first.
    readonly property var audio: settings.wheelVolume === true ? Services.get("audio", 1) : null
    WheelHandler {
        objectName: "wheelVolume"
        property real rest: 0
        enabled: bar.audio !== null && !Shell.editMode
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            if (!bar.audio || !bar.audio.available || !bar.audio.hasDevice)
                return
            rest += (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x) / 120
            const notches = Math.trunc(rest)
            if (notches !== 0) {
                rest -= notches
                bar.audio.stepVolume(notches * (bar.settings.wheelStep > 0 ? bar.settings.wheelStep : 5) / 100)
            }
        }
    }

    GlassSurface {
        id: glass
        anchors.fill: parent
        anchors.margins: bar.gap
        radius: bar.floating ? Math.min(Theme.metrics.radius, height / 2) : 0
        // settings.tint: false keeps the bar clear of the environment tag's tint.
        environment: bar.settings.tint !== false
        quiet: Shell.quiet
    }

    // After repeated crashes the guard starts the shell in safe mode.
    Rectangle {
        id: safeMode
        visible: Shell.safeMode
        anchors.left: glass.left
        anchors.leftMargin: 6
        anchors.verticalCenter: glass.verticalCenter
        width: visible ? banner.implicitWidth + 16 : 0
        height: Math.min(glass.height - 6, banner.implicitHeight + 6)
        radius: height / 2
        color: Theme.colors.error
        Text {
            id: banner
            anchors.centerIn: parent
            text: Shell.blamedPlugin
                  ? qsTr("Safe mode - %1 stopped the shell").arg(Shell.blamedPlugin)
                  : qsTr("Safe mode")
            color: "white"
            font.pixelSize: Math.round(11 * Theme.barTextScale)
            font.family: Theme.fonts.ui
            font.weight: Font.DemiBold
        }
    }

    // The room each slot gets, so none runs past the edge or into the next;
    // what does not fit goes into that slot's » menu. The middle slot is
    // centred, so each side gets the half beside it; with nothing in the
    // middle the two sides share the bar, the end (clock, tray) first.
    readonly property real between: Theme.metrics.spacing * 2
    readonly property real startOffset: start.x - glass.x
    function room(which) {
        const w = glass.width
        if (w <= 0)
            return -1
        if (which === "center")
            return Math.max(0, w - 2 * (Math.max(startOffset, Theme.metrics.padding) + center.moreSize + between))
        const c = center.usedLength
        if (c > 0) {
            const half = w / 2 - c / 2 - between
            return Math.max(0, which === "start" ? half - startOffset : half - Theme.metrics.padding)
        }
        const both = w - startOffset - Theme.metrics.padding - between
        return Math.max(0, which === "start" ? both - end.usedLength
                                             : both - Math.min(start.naturalLength, both / 2))
    }

    WidgetSlot {
        id: start
        name: "start"
        compact: true
        edge: bar.edge
        iconSize: bar.iconPixels
        // Gloss over a busy backdrop: a soft halo behind the text (not
        // over app icons: WidgetSlot leaves those slots alone).
        halo: glass.halo
        haloStrength: glass.textGlow
        maxLength: bar.room("start")
        anchors.left: safeMode.right
        anchors.leftMargin: Theme.metrics.padding
        anchors.verticalCenter: glass.verticalCenter
    }
    WidgetSlot {
        id: center
        name: "center"
        compact: true
        edge: bar.edge
        iconSize: bar.iconPixels
        // Gloss over a busy backdrop: a soft halo behind the text (not
        // over app icons: WidgetSlot leaves those slots alone).
        halo: glass.halo
        haloStrength: glass.textGlow
        maxLength: bar.room("center")
        anchors.centerIn: glass
    }
    WidgetSlot {
        id: end
        name: "end"
        compact: true
        edge: bar.edge
        iconSize: bar.iconPixels
        // Gloss over a busy backdrop: a soft halo behind the text (not
        // over app icons: WidgetSlot leaves those slots alone).
        halo: glass.halo
        haloStrength: glass.textGlow
        maxLength: bar.room("end")
        anchors.right: glass.right
        anchors.rightMargin: Theme.metrics.padding
        anchors.verticalCenter: glass.verticalCenter
    }
}
