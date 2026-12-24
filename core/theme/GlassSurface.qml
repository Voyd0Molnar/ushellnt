// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// The glass panel surfaces and popovers stand on. Widgets never draw their
// own backgrounds; they sit on this, so a theme restyles all of them.
// 0.1: translucent fill, edge highlight and gloss. The refraction shader
// that samples the wallpaper comes later (ARCHITECTURE.md, "Cheap glass").
//
// Glass that holds up: the fill's opacity, the gloss, the reflection and the
// environment tint come from Theme.glassOver(), which keeps the text at
// 4.5:1 with all of them on top, over what is behind - going solid in the
// theme's own colour when nothing less will do. On a reserving bar only the
// wallpaper is ever behind, so the glass measures it there (rarely: when it
// moves, resizes or the wallpaper changes, never per frame); anywhere else
// it assumes the worst. Nothing here looks at the icons on it.
//
// Text glow (Gloss): over a busy backdrop - a wallpaper with dark and bright
// parts under the bar, or anything - textGlow says how much soft halo the
// bar should put behind its text (TextHalo, on the bar's slots). None when
// the theme has no gloss, the glass went solid, Windows' transparency or
// high contrast is on, or the bar says it is quiet (Game mode).
Item {
    id: root
    objectName: "glassSurface"

    property real radius: Theme.metrics.radius
    // A bar (dock, menu bar): takes the environment tag's tint
    // (Theme.environmentColor) - light, so text stays readable; none in
    // high contrast, where the system's colours win.
    property bool environment: false
    // What may be behind the glass: "wallpaper" (a bar that reserves its
    // edge: no window ever goes under it) or "anything" (the worst case:
    // black or white). By default it follows the bar's window.
    property string behind: Window.window && Window.window.mode === "reserve" ? "wallpaper" : "anything"

    // A dock's icons move aside under the pointer (IconWave): the glass is
    // drawn this much longer before and after its own place, which it keeps
    // - so nothing on it moves and the wallpaper is not measured again.
    property real stretchBefore: 0
    property real stretchAfter: 0
    property bool stretchDown: false // along a vertical bar

    // How much lighter than the theme's surface (0..1): a dark dock, whose
    // dark icons would vanish on it. The text's contrast is planned with it.
    property real lift: 0

    // The wallpaper under the glass: { known, lo, hi } (relative luminance).
    property var backdrop: ({ known: false, lo: 0, hi: 1 })
    // Set by the bar: Shell.quiet (Game mode) - no glow then.
    property bool quiet: false

    readonly property bool tinted: root.environment && Theme.environmentColor.valid && !Theme.highContrast
    // The plan: { alpha, surface, gloss, reflection, environment, contrast,
    // solid, legible } - see Theme::glassPlan.
    readonly property var plan: {
        Theme.glassRevision // planned again when the theme, tint or wallpaper change
        const b = root.behind === "wallpaper" && root.backdrop.known ? root.backdrop : { lo: 0, hi: 1 }
        return Theme.glassOver(b.lo, b.hi, root.tinted ? Theme.environmentColor : "transparent",
                               Theme.dark ? 0.3 : 0.22, root.lift)
    }
    // For tests and the bug report: what the glass settled on.
    readonly property real surfaceAlpha: plan.alpha
    readonly property real contrast: plan.contrast
    readonly property bool solid: plan.solid
    // Why it is solid ("" when it is not): "highContrast", "transparency",
    // "energySaver", "tinted", "theme" or "backdrop" (Theme::solidReason).
    // Planned again whenever the wallpaper, theme, scheme, tint or the
    // system's wishes change (Theme.glassRevision, measure()).
    readonly property string solidReason: plan.solidReason || ""
    // Busy: what may be behind spans more than 3:1 from its darkest to its
    // brightest part (the worst case - black to white - always does).
    readonly property bool busy: {
        const b = root.behind === "wallpaper" && root.backdrop.known ? root.backdrop : { lo: 0, hi: 1 }
        return (b.hi + 0.05) / (b.lo + 0.05) > 3
    }
    // 0 (none) .. 1: the halo behind the bar's text (see above).
    readonly property real textGlow: busy && !solid && !quiet && !Theme.reduceTransparency && !Theme.highContrast
                                     ? Math.min(1, Math.max(0, Number(Theme.glass.gloss) || 0)) : 0
    // Whether the bar should draw the halo now: wanted, and drawn with
    // shaders - the software renderer has none, and its text would vanish.
    readonly property bool halo: textGlow > 0 && GraphicsInfo.api !== GraphicsInfo.Software

    function measure() {
        if (root.behind !== "wallpaper" || !root.Window.window || !root.visible || width <= 0 || height <= 0) {
            root.backdrop = { known: false, lo: 0, hi: 1 }
            return
        }
        const p = root.mapToGlobal(0, 0)
        root.backdrop = Theme.backdrop(Qt.rect(Screen.virtualX, Screen.virtualY, Screen.width, Screen.height),
                                       Qt.rect(p.x, p.y, width, height), Screen.name)
    }
    Timer {
        id: measureLater
        interval: 400
        onTriggered: root.measure()
    }
    onWidthChanged: measureLater.restart()
    onHeightChanged: measureLater.restart()
    onBehindChanged: measureLater.restart()
    onVisibleChanged: if (visible) measureLater.restart()
    Component.onCompleted: measureLater.restart()
    Connections {
        target: Theme
        function onChanged() { measureLater.restart() }
    }
    Connections {
        target: root.Window.window
        ignoreUnknownSignals: true
        function onXChanged() { measureLater.restart() }
        function onYChanged() { measureLater.restart() }
        function onScreenChanged() { measureLater.restart() }
    }

    Rectangle {
        id: shadow
        anchors.fill: parent
        anchors.leftMargin: root.stretchDown ? 0 : -root.stretchBefore
        anchors.rightMargin: root.stretchDown ? 0 : -root.stretchAfter
        anchors.topMargin: 2 - (root.stretchDown ? root.stretchBefore : 0)
        anchors.bottomMargin: -3 - (root.stretchDown ? root.stretchAfter : 0)
        radius: root.radius
        color: Theme.colors.shadow
        opacity: 0.6
    }

    Rectangle {
        id: fill
        objectName: "glassFill"
        anchors.fill: parent
        anchors.leftMargin: root.stretchDown ? 0 : -root.stretchBefore
        anchors.rightMargin: root.stretchDown ? 0 : -root.stretchAfter
        anchors.topMargin: root.stretchDown ? -root.stretchBefore : 0
        anchors.bottomMargin: root.stretchDown ? -root.stretchAfter : 0
        radius: root.radius
        color: root.plan.surface
        border.width: Theme.metrics.borderWidth
        border.color: Theme.colors.surfaceBorder
        clip: true

        Rectangle {
            objectName: "environmentTint"
            visible: root.tinted && opacity > 0
            anchors.fill: parent
            radius: parent.radius
            color: Theme.environmentColor
            opacity: root.plan.environment
        }

        // Gloss: the bright upper half of Gloss-style glass.
        Rectangle {
            readonly property real gloss: root.plan.gloss
            visible: gloss > 0
            anchors { left: parent.left; right: parent.right; top: parent.top }
            anchors.margins: Theme.metrics.borderWidth
            height: parent.height / 2
            radius: root.radius - Theme.metrics.borderWidth
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.rgba(1, 1, 1, 0.55 * root.plan.gloss) }
                GradientStop { position: 1; color: Qt.rgba(1, 1, 1, 0.12 * root.plan.gloss) }
            }
        }

        // Reflection: a lit band along the lower edge, like light caught
        // in the front of a glass shelf (Gloss).
        Rectangle {
            readonly property real reflection: root.plan.reflection
            visible: reflection > 0
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            anchors.margins: Theme.metrics.borderWidth
            height: Math.min(parent.height * 0.4, 22)
            radius: root.radius - Theme.metrics.borderWidth
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.rgba(1, 1, 1, 0) }
                GradientStop { position: 0.85; color: Qt.rgba(1, 1, 1, 0.22 * root.plan.reflection) }
                GradientStop { position: 1; color: Qt.rgba(1, 1, 1, 0.45 * root.plan.reflection) }
            }
        }

        // Specular line along the top edge (Liquid): above the text, so
        // it does not count against it.
        Rectangle {
            visible: Theme.glass.highlight > 0
            anchors { left: parent.left; right: parent.right; top: parent.top }
            anchors.leftMargin: root.radius
            anchors.rightMargin: root.radius
            anchors.topMargin: 1
            height: 1
            color: Theme.colors.highlight
            opacity: Theme.glass.highlight
        }
    }
}
