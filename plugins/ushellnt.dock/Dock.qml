// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import UShellNT.Theme

// The dock, with three slots - start, center (the apps) and end (clock,
// tray, status) - in one of three shapes ("style"):
//   dock     one glass shelf centred on its edge (default)
//   bar      one shelf along the whole edge: start at one end, center in
//            the middle, end at the other end (a classic taskbar)
//   islands  a floating capsule per slot at the same places; an empty slot
//            has none (edit mode shows them all, with their +)
// Whatever the shape, widgets that do not fit go into a » menu at their
// slot's inner end instead of past the screen's edge (see WidgetSlot).
//
// Settings (the bar's settings page): size (S/M/L) or an exact height in
// pixels, the apps' icon size, icons magnified under the pointer (the dock
// shape; never with reduced motion), the mouse wheel anywhere on the bar
// turning the volume, the environment tag's tint, and for the bar and
// islands shapes the apps in the middle or right after the start group
// (appsAt). The ones people look for first are also under "Tweaks" in
// the card ("tweak" in plugin.json, Shell.tweakSettings).
Item {
    id: dock

    // Set by the core.
    property string edge: "bottom"
    property string screenName
    property var settings: ({})

    readonly property bool vertical: edge === "left" || edge === "right"
    // An exact height wins over the size; icons larger than the size's
    // shelf make it grow to hold them.
    readonly property int sized: ({ s: 48, m: 56, l: 68 })[settings.size || "m"] || 56
    // Windows' text size (Theme.barTextScale, kept to 1.5 on the bars): the
    // shelf is sized by its icons, which keep their size, so it grows by
    // what a two-line clock or a label needs more - 24 px of text a step,
    // 12 px at 1.5.
    readonly property int textGrowth: Math.round(24 * (Theme.barTextScale - 1))
    readonly property int shelf: (settings.height > 0 ? Math.max(32, Math.min(128, settings.height))
                                  : iconPixels > 0 ? Math.max(sized, iconPixels + 16) : sized) + textGrowth
    // The apps' icons in pixels (0: the theme's), never past the shelf.
    readonly property int iconPixels: settings.iconSize > 0
                                      ? Math.max(16, Math.min(settings.iconSize, settings.height > 0 ? shelf - 12 : 112)) : 0
    readonly property int gap: 6
    readonly property string style: ["dock", "bar", "islands"].indexOf(settings.style) >= 0 ? settings.style : "dock"
    readonly property int pad: Theme.metrics.padding
    // How much icons grow under the pointer: the setting, kept to what the
    // window holds. The window is the reserved strip and, granted by the
    // core, `overhang` more towards the middle of the screen: the icons
    // grow over the desktop while only the strip is kept from windows.
    // Not in edit mode (the widgets are being moved) nor while the dock
    // hides itself (the core grants nothing then).
    readonly property bool magnifies: style === "dock" && settings.magnification !== false && !Theme.reduceMotion
    readonly property int magnifyIcon: iconPixels > 0 ? iconPixels : Theme.metrics.iconSize
    readonly property real magnifyWanted: (settings.magnifyAmount > 0 ? settings.magnifyAmount : 140) / 100
    readonly property int shadowRoom: 8 // the grown icon's shadow
    // How far past the strip the most grown icon reaches: icons sit in the
    // middle of the shelf and grow away from the edge; 2 px clear of the
    // window's side, as `magnify` keeps them.
    readonly property int overhang: magnifies && !Shell.editMode
                                    ? Math.max(0, Math.ceil(magnifyIcon * magnifyWanted - (shelf + magnifyIcon) / 2 - gap + 2) + shadowRoom) : 0
    property int overhangGranted: 0 // set by the core
    // The whole window takes clicks while the pointer is on the shelf (and
    // a moment after, while the icons shrink back); else only the strip.
    readonly property bool overhangOpen: overhangGranted > 0 && (stripHover.hovered || shrinking.running)
    readonly property real magnify: {
        if (!magnifies)
            return 1
        const room = (Math.max(0, overhangGranted - shadowRoom) + gap + (shelf + magnifyIcon) / 2 - 2) / magnifyIcon
        // The icons move aside as they grow, at most by what 1.75 of them
        // grow (IconWave, the pointer on the first): a dock almost as long
        // as its edge has less room for that, a full one none.
        const aside = 1 + Math.max(0, spare) / 2 / (magnifyIcon * 1.75)
        return Math.max(1, Math.min(magnifyWanted, room, aside))
    }
    // The room the shelf leaves along the edge, set by it.
    property real spare: 0
    // How far the dock reaches from the screen's edge: its tips stand clear
    // of that, not of the window with its room for growing icons (BarTip).
    readonly property int tipLine: gap + shelf
    Timer {
        id: shrinking
        interval: 200
    }
    Connections {
        target: stripHover
        function onHoveredChanged() {
            if (!stripHover.hovered)
                shrinking.restart()
        }
    }

    // How much of the edge the core reserves for us.
    property int thickness: shelf + 2 * gap

    // An item's size along the edge.
    function sizeAlong(item) { return vertical ? item.height : item.width }
    // A slot's room, or no limit while the dock has no size yet.
    function limit(room) { return (vertical ? height : width) > 0 ? Math.max(0, room) : -1 }
    // In dark colours the glass is a tone lighter than the theme's, so a
    // dark icon (a terminal) is still seen on it.
    readonly property real lift: Theme.dark ? 0.12 : 0
    // settings.tint: false keeps this dock clear of the environment tag's tint.

    // settings.wheelVolume: the mouse wheel anywhere on the bar turns the
    // volume, wheelStep percent a notch. A widget that uses the wheel itself
    // (the volume, the workspaces) takes it first.
    readonly property var audio: settings.wheelVolume === true ? Services.get("audio", 1) : null
    WheelHandler {
        objectName: "wheelVolume"
        property real rest: 0
        enabled: dock.audio !== null && !Shell.editMode
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            if (!dock.audio || !dock.audio.available || !dock.audio.hasDevice)
                return
            // Notches add up, so a touchpad's small steps count too.
            rest += (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x) / 120
            const notches = Math.trunc(rest)
            if (notches !== 0) {
                rest -= notches
                dock.audio.stepVolume(notches * (dock.settings.wheelStep > 0 ? dock.settings.wheelStep : 5) / 100)
            }
        }
    }

    // After repeated crashes the guard starts the shell in safe mode.
    component SafeModeBanner: Rectangle {
        visible: Shell.safeMode
        width: visible ? banner.implicitWidth + 20 : 0
        height: visible ? banner.implicitHeight + 10 : 0
        radius: height / 2
        color: Theme.colors.error
        Text {
            id: banner
            anchors.centerIn: parent
            text: Shell.blamedPlugin
                  ? qsTr("Safe mode - %1 stopped the shell").arg(Shell.blamedPlugin)
                  : qsTr("Safe mode")
            color: "white"
            font.pixelSize: Math.round(12 * Theme.barTextScale)
            font.family: Theme.fonts.ui
            font.weight: Font.DemiBold
        }
    }

    // A slot's content laid out along the edge.
    component Strip: Grid {
        flow: dock.vertical ? Grid.TopToBottom : Grid.LeftToRight
        columns: dock.vertical ? 1 : -1
        rows: dock.vertical ? -1 : 1
        spacing: Theme.metrics.spacing * 2
        verticalItemAlignment: Grid.AlignVCenter
        horizontalItemAlignment: Grid.AlignHCenter
    }

    // Only one shape is built: its slots load the widgets. It fills the
    // strip at the edge; the overhang past it is only for growing icons.
    Loader {
        id: strip
        x: dock.edge === "right" ? dock.width - width : 0
        y: dock.edge === "bottom" ? dock.height - height : 0
        width: dock.vertical ? Math.min(dock.width, dock.thickness) : dock.width
        height: dock.vertical ? dock.height : Math.min(dock.height, dock.thickness)
        sourceComponent: dock.style === "dock" ? shelfShape : spreadShape
        HoverHandler {
            id: stripHover
        }
    }

    // --- dock: one centred shelf ------------------------------------------
    Component {
        id: shelfShape
        Item {
    GlassSurface {
        id: shelfGlass
        environment: dock.settings.tint !== false
        lift: dock.lift
        quiet: Shell.quiet
        anchors.centerIn: parent
        width: dock.vertical ? dock.shelf : Math.min(shelfContent.implicitWidth + 2 * dock.pad, dock.width - 2 * dock.gap)
        height: dock.vertical ? Math.min(shelfContent.implicitHeight + 2 * dock.pad, dock.height - 2 * dock.gap) : dock.shelf

        // The wave under the pointer. The shelf keeps its place and only its
        // glass is drawn longer, so the pointer leaves it where it ends at
        // rest. It comes and goes smoothly and follows the pointer at once.
        readonly property real spare: (dock.vertical ? dock.height - height : dock.width - width) - 2 * dock.gap
        onSpareChanged: dock.spare = spare
        Component.onCompleted: dock.spare = spare
        property real wavePoint: 0
        // An icon is being dragged: it follows the pointer, not the wave.
        readonly property bool held: shelfStart.waveHeld || shelfCenter.waveHeld || shelfEnd.waveHeld
        property real waveAmount: shelfHover.hovered && dock.magnify > 1 && !Shell.editMode && !held ? 1 : 0
        Behavior on waveAmount {
            NumberAnimation { duration: shelfHover.hovered ? 120 : 180; easing.type: Easing.OutCubic }
        }
        HoverHandler {
            id: shelfHover
            enabled: dock.magnify > 1
            onPointChanged: {
                if (hovered)
                    shelfGlass.wavePoint = dock.vertical ? point.position.y : point.position.x
            }
        }
        function waveAt(slot) {
            return wavePoint - (dock.vertical ? shelfContent.y + slot.y : shelfContent.x + slot.x)
        }
        stretchDown: dock.vertical
        stretchBefore: shelfStart.waveBefore + shelfCenter.waveBefore + shelfEnd.waveBefore
        stretchAfter: shelfStart.waveAfter + shelfCenter.waveAfter + shelfEnd.waveAfter

        Strip {
            id: shelfContent
            anchors.centerIn: parent
            // The room along the edge, the safe-mode banner and the gaps
            // between the slots taken off. The sides (start menu, clock,
            // tray) get what the apps leave, at least a quarter each; the
            // apps get the rest. What does not fit goes into a » menu.
            readonly property real room: (dock.vertical ? dock.height : dock.width) - 2 * dock.gap - 2 * dock.pad
                                         - (shelfBanner.visible ? dock.sizeAlong(shelfBanner) + spacing : 0) - 2 * spacing
            readonly property real side: Math.max((room - shelfCenter.naturalLength) / 2, room / 4)
            SafeModeBanner { id: shelfBanner }
            WidgetSlot {
                id: shelfStart
                name: "start"
                wavePoint: shelfGlass.waveAt(shelfStart)
                waveAmount: shelfGlass.waveAmount
                waveShift: -shelfCenter.waveBefore - shelfEnd.waveBefore
                vertical: dock.vertical
                edge: dock.edge
                iconSize: dock.iconPixels
                magnify: dock.magnify
                // Gloss over a busy backdrop: a soft halo behind the text
                // (WidgetSlot leaves app icons and growing icons alone).
                halo: shelfGlass.halo
                haloStrength: shelfGlass.textGlow
                maxLength: dock.limit(shelfContent.side)
            }
            WidgetSlot {
                id: shelfCenter
                name: "center"
                wavePoint: shelfGlass.waveAt(shelfCenter)
                waveAmount: shelfGlass.waveAmount
                waveShift: shelfStart.waveAfter - shelfEnd.waveBefore
                vertical: dock.vertical
                edge: dock.edge
                iconSize: dock.iconPixels
                magnify: dock.magnify
                // Gloss over a busy backdrop: a soft halo behind the text
                // (WidgetSlot leaves app icons and growing icons alone).
                halo: shelfGlass.halo
                haloStrength: shelfGlass.textGlow
                maxLength: dock.limit(shelfContent.room - shelfStart.usedLength - shelfEnd.usedLength)
            }
            WidgetSlot {
                id: shelfEnd
                name: "end"
                wavePoint: shelfGlass.waveAt(shelfEnd)
                waveAmount: shelfGlass.waveAmount
                waveShift: shelfStart.waveAfter + shelfCenter.waveAfter
                vertical: dock.vertical
                edge: dock.edge
                iconSize: dock.iconPixels
                magnify: dock.magnify
                // Gloss over a busy backdrop: a soft halo behind the text
                // (WidgetSlot leaves app icons and growing icons alone).
                halo: shelfGlass.halo
                haloStrength: shelfGlass.textGlow
                maxLength: dock.limit(shelfContent.side)
            }
        }
    }
        }
    }

    // --- bar and islands: start / center / end at their places ------------
    Component {
        id: spreadShape
    Item {
        id: spread
        anchors.fill: parent
        anchors.margins: dock.gap
        readonly property bool islands: dock.style === "islands"
        // settings.appsAt "start": the middle group right after the start
        // group (a classic taskbar's left-aligned buttons), not centred.
        readonly property bool centred: dock.settings.appsAt !== "start"

        // The whole-edge shelf of "bar".
        GlassSurface {
            id: spreadGlass
            environment: dock.settings.tint !== false
            lift: dock.lift
            quiet: Shell.quiet
            visible: !spread.islands
            anchors.fill: parent
        }

        // The room each slot gets along the edge (see the menu bar): the
        // middle is centred, so each side has the half beside it; with
        // nothing in the middle the sides share, the end first. Each
        // island's padding comes off. What does not fit goes into a » menu.
        readonly property real along: dock.vertical ? height : width
        readonly property real between: dock.gap
        function room(which) {
            if (along <= 0)
                return -1
            const own = 2 * dock.pad + (which === "start" && spreadBanner.visible
                                        ? dock.sizeAlong(spreadBanner) + Theme.metrics.spacing * 2 : 0)
            if (!centred) {
                // In a row from the start: the start group takes up to half,
                // the middle what the sides leave, the end what is left of
                // the middle's natural length (no loop between them).
                const islandsPad = 6 * dock.pad + 2 * between
                if (which === "start")
                    return Math.max(0, along / 2 - between - own)
                if (which === "center")
                    return Math.max(0, along - islandsPad - spreadStart.usedLength - spreadEnd.usedLength)
                return Math.max(0, along - islandsPad - spreadStart.usedLength
                                       - Math.min(spreadCenter.naturalLength, along / 2))
            }
            if (which === "center")
                return Math.max(0, along - 2 * dock.pad - 2 * (2 * dock.pad + spreadCenter.moreSize + between))
            const c = spreadCenter.usedLength
            if (c > 0)
                return Math.max(0, along / 2 - (c + 2 * dock.pad) / 2 - between - own)
            const both = along - between - 4 * dock.pad
            return Math.max(0, which === "start" ? both - spreadEnd.usedLength - (own - 2 * dock.pad)
                                                 : both - Math.min(spreadStart.naturalLength, both / 2))
        }

        Island {
            id: startIsland
            barGlow: spreadGlass.textGlow
            barHalo: spreadGlass.halo
            objectName: "island:start"
            anchors.left: dock.vertical ? undefined : parent.left
            anchors.top: dock.vertical ? parent.top : undefined
            anchors.horizontalCenter: dock.vertical ? parent.horizontalCenter : undefined
            anchors.verticalCenter: dock.vertical ? undefined : parent.verticalCenter
            Strip {
                anchors.centerIn: parent
                SafeModeBanner { id: spreadBanner }
                WidgetSlot {
                    id: spreadStart
                    name: "start"
                    vertical: dock.vertical
                    edge: dock.edge
                    iconSize: dock.iconPixels
                    magnify: dock.magnify
                    halo: startIsland.halo
                    haloStrength: startIsland.textGlow
                    maxLength: spread.room("start")
                }
            }
        }
        Island {
            id: centerIsland
            objectName: "island:center"
            barGlow: spreadGlass.textGlow
            barHalo: spreadGlass.halo
            anchors.centerIn: spread.centred ? parent : undefined
            // At the start: right after the start group (or the edge).
            anchors.left: spread.centred || dock.vertical ? undefined
                          : (startIsland.visible ? startIsland.right : parent.left)
            anchors.leftMargin: startIsland.visible ? spread.between : 0
            anchors.top: spread.centred || !dock.vertical ? undefined
                         : (startIsland.visible ? startIsland.bottom : parent.top)
            anchors.topMargin: startIsland.visible ? spread.between : 0
            anchors.verticalCenter: spread.centred || dock.vertical ? undefined : parent.verticalCenter
            anchors.horizontalCenter: spread.centred || !dock.vertical ? undefined : parent.horizontalCenter
            Strip {
                anchors.centerIn: parent
                WidgetSlot {
                    id: spreadCenter
                    name: "center"
                    vertical: dock.vertical
                    edge: dock.edge
                    iconSize: dock.iconPixels
                    magnify: dock.magnify
                    halo: centerIsland.halo
                    haloStrength: centerIsland.textGlow
                    maxLength: spread.room("center")
                }
            }
        }
        Island {
            id: endIsland
            objectName: "island:end"
            barGlow: spreadGlass.textGlow
            barHalo: spreadGlass.halo
            anchors.right: dock.vertical ? undefined : parent.right
            anchors.bottom: dock.vertical ? parent.bottom : undefined
            anchors.horizontalCenter: dock.vertical ? parent.horizontalCenter : undefined
            anchors.verticalCenter: dock.vertical ? undefined : parent.verticalCenter
            Strip {
                anchors.centerIn: parent
                WidgetSlot {
                    id: spreadEnd
                    name: "end"
                    vertical: dock.vertical
                    edge: dock.edge
                    iconSize: dock.iconPixels
                    magnify: dock.magnify
                    halo: endIsland.halo
                    haloStrength: endIsland.textGlow
                    maxLength: spread.room("end")
                }
            }
        }
    }
    }

    // One capsule around a slot's content (islands), or just its place (bar).
    component Island: Item {
        id: island
        default property alias content: holder.data
        readonly property Item strip: holder.children.length > 0 ? holder.children[0] : null
        readonly property bool empty: !strip || (dock.vertical ? strip.implicitHeight : strip.implicitWidth) <= 0
        width: dock.vertical ? dock.shelf : (empty ? 0 : strip.implicitWidth + 2 * dock.pad)
        height: dock.vertical ? (empty ? 0 : strip.implicitHeight + 2 * dock.pad) : dock.shelf
        visible: !empty
        // The whole-edge shelf's glow ("bar"); an island has its own.
        property real barGlow: 0
        property bool barHalo: false
        readonly property real textGlow: dock.style === "islands" ? islandGlass.textGlow : barGlow
        readonly property bool halo: dock.style === "islands" ? islandGlass.halo : barHalo

        GlassSurface {
            id: islandGlass
            environment: dock.settings.tint !== false
            lift: dock.lift
            quiet: Shell.quiet
            visible: dock.style === "islands"
            anchors.fill: parent
        }
        // Its slot puts the halo (halo, textGlow) on itself: WidgetSlot.
        Item {
            id: holder
            anchors.fill: parent
        }
    }
}
