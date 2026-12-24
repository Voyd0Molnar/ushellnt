// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Glass slider on the bars' settings page: how tinted the glass of every
// bar is, from clear to fully tinted (the layout's "glassTint"). The bars
// follow while it is dragged; letting go saves it as one undo step. Where
// the theme keeps the glass more tinted so text stays readable - over
// anything, or over this bar's own wallpaper - the track shows it, and a
// line says so: a tint below it looks the same. When the glass went solid on
// its own, the line says why (GlassSurface.solidReason).
//
//   GlassSlider { window: theBarsWindow }
ColumnLayout {
    id: glassSlider
    objectName: "glassSliderRow"

    // The bar the page is for: its glass says what is behind it.
    property var window: null

    readonly property var setting: Shell.layoutRevision >= 0 ? Shell.glassTintSetting() : ({ value: 0.5, editable: false })
    // The least tint the theme keeps: over this bar's measured wallpaper
    // when it has one, else over anything.
    readonly property real floor: {
        Theme.glassRevision // again when the theme, the tint or the wallpaper change
        const glass = glassSlider.barGlass
        const b = glass && glass.behind === "wallpaper" && glass.backdrop && glass.backdrop.known
                  ? glass.backdrop : { lo: 0, hi: 1 }
        return Math.max(0, Math.min(1, Theme.tintFloorOver(b.lo, b.hi)))
    }
    // Why the glass is solid on its own: this bar's glass, or the worst
    // case (Theme.glass) when the page found none. "" when it is not, or
    // only because the user asked for fully tinted.
    readonly property string solidReason: {
        Theme.glassRevision
        const why = glassSlider.barGlass ? glassSlider.barGlass.solidReason : (Theme.glass.solidReason || "")
        return why === "tinted" ? "" : why
    }
    function reasonText(why) {
        switch (why) {
        case "highContrast":
            return qsTr("High contrast is on: the bars use its colours, solid.")
        case "transparency":
            return qsTr("Windows' transparency effects are off: the bars are solid.")
        case "energySaver":
            return qsTr("The energy saver is on: the bars are solid until it is off.")
        case "plainLook":
            switch (Theme.plainLook) {
            case "safeMode":
                return qsTr("Safe mode: the bars are solid and nothing moves until the next normal start.")
            case "software":
                return qsTr("The shell draws without the graphics card here: the bars are solid and nothing moves.")
            case "slowFrames":
                return qsTr("The bars drew too slowly on this computer: they are solid and nothing moves until the next start.")
            }
            return ""
        case "theme":
            return qsTr("This theme's text and surface colours are too close for glass: the bars are solid.")
        case "backdrop":
            return qsTr("Solid here: over this wallpaper no clearer glass keeps the text readable.")
        }
        return ""
    }
    // The bar's glass, found when the page opens (the first one shown).
    property Item barGlass: null
    function findGlass(item) {
        if (!item)
            return null
        if (item.objectName === "glassSurface" && item.visible)
            return item
        for (let i = 0; i < item.children.length; ++i) {
            const found = findGlass(item.children[i])
            if (found)
                return found
        }
        return null
    }
    function refresh() {
        barGlass = window && window.contentItem ? findGlass(window.contentItem) : null
    }
    onWindowChanged: refresh()
    onVisibleChanged: {
        if (visible)
            refresh()
        else
            settle()
    }

    // A tint being shown but not saved yet (a drag, or keys still coming).
    property bool previewing: false
    function preview(value) {
        previewing = true
        Shell.previewGlassTint(value)
    }
    function commit() {
        saveLater.stop()
        if (!previewing)
            return
        previewing = false
        Shell.setGlassTint(slider.value)
    }
    // Closed in the middle of a change: what was there stays.
    function settle() {
        saveLater.stop()
        if (previewing) {
            previewing = false
            Shell.previewGlassTint(-1)
        }
    }
    Component.onDestruction: settle()

    // Arrow keys: saved once they stop, still one undo step.
    Timer {
        id: saveLater
        interval: 600
        onTriggered: glassSlider.commit()
    }

    spacing: 4

    RowLayout {
        spacing: 10
        Layout.fillWidth: true
        Text {
            Layout.fillWidth: true
            Layout.preferredWidth: 220
            text: qsTr("Glass")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.textScale)
            ToolTip.text: qsTr("How tinted the glass of every bar is.")
            ToolTip.visible: glassTip.hovered
            ToolTip.delay: 500
            HoverHandler { id: glassTip }
        }
        Text {
            text: qsTr("Clear")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.textScale)
        }
        Slider {
            id: slider
            objectName: "glassSlider"
            Layout.preferredWidth: 180
            from: 0
            to: 1
            stepSize: 0.01
            enabled: glassSlider.setting.editable === true && !Theme.reduceTransparency && !Theme.highContrast
                     && !Theme.energySaver
            value: Number(glassSlider.setting.value)
            Accessible.name: qsTr("Glass")
            // Narrator reads a bare 0..1 otherwise.
            Accessible.description: qsTr("%1 % tinted").arg(Math.round(value * 100))

            onMoved: {
                glassSlider.preview(value)
                if (!pressed)
                    saveLater.restart()
            }
            onPressedChanged: if (!pressed) glassSlider.commit()

            // Where the theme holds the glass: the part of the track below
            // the floor, shaded.
            Rectangle {
                objectName: "glassFloorMark"
                visible: glassSlider.floor > 0.005
                x: slider.leftPadding
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: slider.availableWidth * glassSlider.floor
                height: 6
                radius: 3
                color: Theme.colors.textSecondary
                opacity: 0.35
                z: -1
            }
        }
        Text {
            text: qsTr("Tinted")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.textScale)
        }
    }
    // Windows' own blur behind the menus and cards (the layout's
    // "backdrop"): Windows 11 22H2 and later, with transparency effects on.
    CheckBox {
        id: blurBox
        objectName: "blurBehind"
        Layout.fillWidth: true
        readonly property bool possible: Theme.backdropPossible && !Theme.reduceTransparency && !Theme.highContrast
                                         && !Theme.energySaver
        text: qsTr("Blur what is behind menus and cards")
        checked: Theme.backdropSetting !== "drawn"
        enabled: glassSlider.setting.blurEditable === true && possible
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(13 * Theme.textScale)
        Accessible.description: glassSlider.setting.blurFixed === true ? qsTr("Set by your organisation")
                                : !possible ? qsTr("Needs Windows 11 version 22H2 or later with transparency effects on.")
                                : qsTr("Windows blurs the windows behind the shell's menus and cards.")
        ToolTip.text: Accessible.description
        ToolTip.visible: hovered
        ToolTip.delay: 500
        // Saved or refused, it shows what the layout now says.
        onToggled: {
            Shell.setTweak(null, "look/blurBehind", checked)
            checked = Qt.binding(() => Theme.backdropSetting !== "drawn")
        }
    }
    Text {
        objectName: "glassFloor"
        Layout.fillWidth: true
        Layout.maximumWidth: 460
        visible: text !== ""
        wrapMode: Text.Wrap
        text: glassSlider.solidReason !== ""
              ? glassSlider.reasonText(glassSlider.solidReason)
              : glassSlider.floor > 0.005
                ? qsTr("Kept at least %1 % tinted so text stays readable.").arg(Math.round(glassSlider.floor * 100))
                : ""
        // Brighter while the slider is below it: that part changes nothing.
        color: slider.value < glassSlider.floor ? Theme.colors.text : Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(11 * Theme.textScale)
    }
}
