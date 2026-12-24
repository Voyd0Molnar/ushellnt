// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls

// A popover: a card next to a widget, in its own window so the bar never
// cuts it off. openNear() puts it on the side away from the bar's screen
// edge - above a dock at the bottom, below a menu bar, beside a vertical
// bar - centred on the widget and kept on the screen.
//
//   Popover { id: pop; contentItem: ... }
//   TapHandler { onTapped: pop.openNear(root) }
//
// From a menu's entry: pop.openFromMenu(root), see there.
//
// From the keyboard (a widget's keyboardActivate(tile)), openNear(item,
// focusBack): the card takes the keyboard - keyboardItem, else the first
// control Tab reaches in it - Tab and Shift+Tab stay inside, and Esc closes
// it with the keyboard back on `focusBack` (an item, or true for `item`).
//
// Made when first wanted: a card given as `content` (a Component) instead
// of `contentItem` is built on its first opening and kept, so a bar that
// starts does not build cards nobody opens. Some seconds after its bar is
// on screen it is built at low priority anyway (prewarm), so even the
// first opening is instant; prewarmAfter: 0 leaves it to the first opening.
//
//   Popover { id: pop; content: Component { ColumnLayout { ... } } }
//
// A card that code outside it reaches into by id (built with the popover,
// not when wanted) goes in `card` instead: it scrolls like a built-when-
// wanted card. A card set as `contentItem` replaces all of this.
//
//   Popover { id: pop; card: ColumnLayout { id: list; ... } }
//
// Kept to its monitor: the card is never larger than the free room on its
// side of the widget (the monitor's free area less the bar and a margin).
// A `content` or `card` card taller than that scrolls - the wheel, a drag,
// PageUp/PageDown, and the keyboard's item is always scrolled into view
// (showItem() for a list that moves a highlight of its own rather than
// the keyboard); a card set as contentItem is cut at the edge instead. It is
// placed again when its text grows (Windows' text size), its monitor
// changes size or scale, or its card changes size while open, and it
// closes - the keyboard back where it came from, as with Esc - when its
// monitor goes away.
//
// A click past the card closes it and still does what it was meant to:
// with the calendar open one click on another button of the bar opens that
// one (PointerWatch.passClicks). On the widget it was opened from the click
// only closes it, unless openerCloses is false.
Popup {
    id: popover

    // Space between the widget and the card: a breath off the bar
    // (docs/design/2026-12, spacing from the ZORIA session's review).
    property int gap: 6
    // The bar's edge the card was placed away from: "bottom", "top", "left" or "right".
    property string edge: "bottom"

    // Opened from the keyboard (see above): what takes it in the card (null:
    // the first control Tab reaches), and where it goes back on closing.
    property Item keyboardItem: null
    property bool fromKeyboard: false
    property Item focusBack: null

    // Kept to its monitor (see above): the most room the card has there,
    // worked out on each placing; the widget it was opened near and the
    // monitor that is on ("" before the first opening).
    property int margin: 8
    property real maxWidth: 100000
    property real maxHeight: 100000
    property Item anchorItem: null
    property string screenName: ""
    // A left click on that widget only closes the card (see above); false
    // for a card the widget's click does not open and close, as the apps'
    // thumbnails that come with the pointer.
    property bool openerCloses: true
    // Taller than the room it has: the card scrolls (`content` and `card`
    // cards; see above).
    readonly property bool scrolls: popover.contentItem === scroller && scroller.interactive
    // The card's whole height with the padding, also when it is taller than
    // the room (implicitHeight is then kept to the room and the card scrolls).
    readonly property real naturalHeight: (popover.contentItem === scroller ? scroller.body.implicitHeight
                                           : popover.contentItem ? popover.contentItem.implicitHeight : 0)
                                          + popover.topPadding + popover.bottomPadding
    width: Math.min(implicitWidth, maxWidth)
    height: Math.min(implicitHeight, maxHeight)

    // The card built on first use (see above) and whether it has been.
    // A popover with a contentItem of its own has no lazy card: `content`
    // is then left unused (lazyCard below is never made).
    property Component content: null
    property bool made: false
    readonly property Item madeItem: lazyCard ? lazyCard.item : null
    // Milliseconds after its bar shows before the card is built anyway;
    // 0: never ahead of the first opening.
    property int prewarmAfter: 6000
    // A card built with the popover (see above): put in the scrolling area
    // and as wide as it. Both `card` and `content` set: the card wins and
    // `content` is never built.
    property Item card: null
    onCardChanged: popover.adoptCard()
    // contentItem is a deferred property of Popup: the scrolling area may
    // only be there after the card was set.
    onContentItemChanged: popover.adoptCard()
    function adoptCard() {
        if (!popover.card || popover.contentItem !== scroller)
            return
        popover.card.parent = scroller.contentItem
        popover.card.x = 0
        popover.card.y = 0
        popover.card.width = Qt.binding(() => scroller.width)
    }
    // Build the card now: at once (an opening), or in the background.
    function make(background) {
        if (!popover.content || !lazyCard || popover.card)
            return
        if (background) {
            if (!popover.made) {
                lazyCard.asynchronous = true
                popover.made = true
            }
            return
        }
        // A background build still going: finished here and now.
        lazyCard.asynchronous = false
        popover.made = true
    }
    function prewarm() { popover.make(true) }

    // The card in a Flickable: still, unless it is taller than the room
    // its monitor leaves (maxHeight), then it scrolls.
    contentItem: Flickable {
        id: scroller
        objectName: "popoverScroller"
        // What it scrolls: the card built with the popover, else the one
        // built when wanted.
        readonly property Item body: popover.card ? popover.card : lazyCard
        // Asks for no more than the room (maxWidth, maxHeight less the
        // padding): the popover's own implicit size is then never larger
        // than its monitor leaves. Qt 6.8 sizes a Popup.Window's window from
        // the popup's implicit size and resizes the popup to it, which left
        // a card taller than the room unscrolled and off the monitor (VM
        // run 18: longMixerScrolls, popoverFollowsTheTextSize). The card's
        // full height is naturalHeight.
        implicitWidth: Math.min(body.implicitWidth,
                                Math.max(0, popover.maxWidth - popover.leftPadding - popover.rightPadding))
        implicitHeight: Math.min(body.implicitHeight,
                                 Math.max(0, popover.maxHeight - popover.topPadding - popover.bottomPadding))
        contentWidth: width
        contentHeight: Math.max(body.height, body.implicitHeight)
        interactive: contentHeight > height + 0.5
        clip: interactive
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        // The keyboard's item, wherever Tab or the arrows take it, is shown.
        readonly property Item focusedItem: Window.activeFocusItem
        onFocusedItemChanged: popover.showItem(focusedItem)
        onHeightChanged: popover.showItem(focusedItem)
        Keys.onPressed: (event) => {
            if (!scroller.interactive)
                return
            const page = Math.max(20, scroller.height * 0.9)
            if (event.key === Qt.Key_PageDown)
                scroller.contentY = Math.min(scroller.contentHeight - scroller.height, scroller.contentY + page)
            else if (event.key === Qt.Key_PageUp)
                scroller.contentY = Math.max(0, scroller.contentY - page)
            else
                return
            event.accepted = true
        }
        // Only when the card overflows, over it (no room taken from the card).
        ScrollIndicator.vertical: ScrollIndicator {
            id: indicator
            objectName: "popoverScrollIndicator"
            visible: scroller.interactive
            padding: 2
            contentItem: Rectangle {
                implicitWidth: 4
                implicitHeight: 24
                radius: width / 2
                color: Theme.colors.textSecondary
                opacity: indicator.active ? 0.8 : 0.35
                Behavior on opacity { NumberAnimation { duration: Theme.motion.fast } }
            }
        }

        Loader {
            id: lazyCard
            width: scroller.width
            active: popover.made && popover.content !== null && popover.card === null
            sourceComponent: popover.content
        }
    }
    // Scrolls `item` (inside the card) into view; nothing when the card
    // does not scroll or the item is not in it.
    function showItem(item) {
        // The card itself (a card that keeps the keyboard, as the sound
        // mixer does when opened with the mouse) stays at its top.
        if (!item || item === scroller.body || popover.contentItem !== scroller || !scroller.interactive)
            return
        let inside = false
        for (let p = item; p; p = p.parent) {
            if (p === scroller.contentItem) {
                inside = true
                break
            }
        }
        if (!inside)
            return
        const at = item.mapToItem(scroller.contentItem, 0, 0)
        const pad = 6
        const bottom = scroller.contentHeight - scroller.height
        if (at.y < scroller.contentY)
            scroller.contentY = Math.max(0, at.y - pad)
        else if (at.y + item.height > scroller.contentY + scroller.height)
            scroller.contentY = Math.max(0, Math.min(bottom, at.y + item.height - scroller.height + pad))
    }
    // Counted from when its widget is shown and laid out on a bar (another
    // item's Window cannot be read from here: the widget stands for it).
    // A property, not a child: a popover's children go into its card.
    property Timer prewarmTimer: Timer {
        interval: Math.max(1, popover.prewarmAfter)
        running: popover.prewarmAfter > 0 && !popover.made && popover.content !== null
                 && popover.parent !== null && popover.parent.visible && popover.parent.width > 0
        onTriggered: popover.prewarm()
    }

    // The first item inside the card that Tab reaches; null without one.
    function firstFocusable() {
        const content = popover.contentItem
        if (!content)
            return null
        if (content.activeFocusOnTab && content.visible && content.enabled)
            return content
        const next = content.nextItemInFocusChain(true)
        for (let p = next; p; p = p.parent) {
            if (p === content)
                return next
        }
        return null
    }
    function takeKeyboard() {
        if (!popover.opened || !popover.fromKeyboard)
            return
        const target = popover.keyboardItem || popover.firstFocusable()
        if (target)
            target.forceActiveFocus(Qt.TabFocusReason)
        else if (popover.scrolls)
            scroller.forceActiveFocus(Qt.PopupFocusReason) // PageUp/PageDown scroll, Esc closes
        else
            popover.forceActiveFocus(Qt.PopupFocusReason) // Esc still closes it
    }
    function keyboardClosed() {
        if (!popover.fromKeyboard)
            return
        const back = popover.focusBack
        popover.fromKeyboard = false
        popover.focusBack = null
        if (back && back.visible)
            back.forceActiveFocus(Qt.PopupFocusReason)
    }
    // Connected here, so a popover's own onOpened and onClosed stay its own.
    // One Component.onCompleted only: a second one in the same object is a
    // QML error ("Property value set multiple times") that leaves the
    // component, and so every popover, unmade.
    Component.onCompleted: {
        popover.adoptCard()
        popover.closed.connect(popover.keyboardClosed)
        popover.aboutToShow.connect(() => popover.make(false))
        popover.aboutToShow.connect(() => PointerWatch.passClicks(
            popover.background, popover.openerCloses ? (popover.anchorItem || popover.parent) : null))
        popover.closed.connect(() => popover.followScreen(null))
    }
    // "popover.opened" is Popup's opened property (a bool), not the signal,
    // so it cannot be connected to from script. A handler here and one in a
    // popover of its own both run: the popover's onOpened stays its own.
    // The blur is asked for here too: the popup's own window exists only
    // once it is open.
    onOpened: {
        popover.opening = false
        popover.placeAgain()
        Qt.callLater(popover.takeKeyboard)
        popover.blurred = Theme.blurBehind(popover.background, "popover")
    }
    // Windows blurs what is behind the card (Theme.systemBackdrop, asked
    // for each time it opens): the card is lighter over it.
    property bool blurred: false
    readonly property bool wantsBlur: Theme.systemBackdrop
    onWantsBlurChanged: if (popover.opened) popover.blurred = Theme.blurBehind(popover.background, "popover")
    // Destroyed while open (its bar taken away with it: closed() is never
    // sent): its monitor's signals let go of it, nothing is placed later.
    Component.onDestruction: {
        popover.placeTimer.stop()
        popover.followScreen(null)
    }

    property bool opening: false
    onAboutToShow: popover.opening = true
    onAboutToHide: popover.opening = false

    popupType: Popup.Window
    // One padding for every popover: its words 16 px from the edge.
    padding: 16
    focus: true

    background: Rectangle {
        objectName: "popoverCard"
        color: popover.blurred && Theme.colors.cardBlurred ? Theme.colors.cardBlurred : Theme.colors.card
        // Windows rounds a blurred window by 8 px itself: the card too.
        radius: popover.blurred ? 8 : Theme.metrics.radiusSmall
        border.color: Theme.colors.surfaceBorder
        border.width: Theme.metrics.borderWidth
    }

    // Grows out of the bar it belongs to and fades in; goes quicker than it
    // came. Theme.motion is 0 when Windows' animations are off.
    transformOrigin: popover.edge === "top" ? Popup.Top : popover.edge === "left" ? Popup.Left
                   : popover.edge === "right" ? Popup.Right : Popup.Bottom
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motion.fast }
        NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: Theme.motion.fast; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motion.exit }
        NumberAnimation { property: "scale"; from: 1; to: 0.98; duration: Theme.motion.exit; easing.type: Easing.InCubic }
    }

    // The screen a global point is on (another item's Window attached
    // property cannot be read from here). On none (monitors of mixed scale
    // leave gaps between them in Qt's coordinates): the nearest one, so
    // the card is still kept on a screen.
    function screenAt(g) {
        const screens = Qt.application.screens
        let nearest = null, best = Infinity
        for (let i = 0; i < screens.length; ++i) {
            const s = screens[i]
            if (g.x >= s.virtualX && g.x < s.virtualX + s.width && g.y >= s.virtualY && g.y < s.virtualY + s.height)
                return s
            const dx = Math.max(s.virtualX - g.x, 0, g.x - (s.virtualX + s.width - 1))
            const dy = Math.max(s.virtualY - g.y, 0, g.y - (s.virtualY + s.height - 1))
            if (dx * dx + dy * dy < best) {
                best = dx * dx + dy * dy
                nearest = s
            }
        }
        return nearest
    }
    // The edge of the bar `item` sits on: its bar's own (the outermost
    // item with an edge, the bar's root, which the core tells). Not the
    // screen edge nearest to it: a clock at the end of a full-width bar is
    // nearer the screen's side than its bottom, and the card opened beside
    // it, out past the bar. Off a bar (a panel): the nearest screen edge.
    function nearestEdge(item) {
        let barEdge = ""
        for (let a = item; a; a = a.parent) {
            if (typeof a.edge === "string" && ["top", "bottom", "left", "right"].indexOf(a.edge) >= 0)
                barEdge = a.edge
        }
        if (barEdge !== "")
            return barEdge
        const g = item.mapToGlobal(item.width / 2, item.height / 2)
        const scr = screenAt(g)
        if (!scr)
            return "bottom"
        const d = { top: g.y - scr.virtualY, bottom: scr.virtualY + scr.height - g.y,
                    left: g.x - scr.virtualX, right: scr.virtualX + scr.width - g.x }
        let best = "bottom"
        for (const e in d) {
            if (d[e] < d[best])
                best = e
        }
        return best
    }

    function openNear(item, focusBack) {
        if (!item)
            item = parent
        popover.make(false) // its size is the card's: built before measuring
        popover.fromKeyboard = !!focusBack
        popover.focusBack = focusBack === true ? item : (focusBack ? focusBack : null)
        popover.anchorItem = item
        popover.place()
        open()
    }

    // From a menu's entry: a moment after the menu went. Its going hands
    // the foreground to the program that had it, told to Qt an event later,
    // and Qt closes every popup then - the card opened at once was gone
    // before it was seen (Windows 11, another program's window in front).
    function openFromMenu(item) {
        popover.make(false)
        popover.menuItem = item
        popover.menuTimer.restart()
    }
    property Item menuItem: null
    property Timer menuTimer: Timer {
        interval: 80
        onTriggered: popover.openNear(popover.menuItem)
    }

    // Puts the card beside its widget (anchorItem), as large as the room on
    // that side of it lets it be (see above).
    function place() {
        const item = popover.anchorItem
        if (!item || !parent)
            return
        edge = nearestEdge(item)
        const centre = item.mapToGlobal(item.width / 2, item.height / 2)
        const scr = screenAt(centre)
        popover.screenName = scr ? scr.name : ""
        popover.followScreen(scr)
        // The room: the monitor's free area, on the card's side of the widget.
        let room = null
        if (scr) {
            let area = Theme.screenArea(Qt.point(centre.x, centre.y))
            if (!area || area.width <= 0 || area.height <= 0)
                area = Qt.rect(scr.virtualX, scr.virtualY, scr.width, scr.height)
            const at = item.mapToGlobal(0, 0)
            // The free area ends at the bar: there the gap counts, not the
            // margin kept from the screen's edges.
            const off = side => side === edge ? Math.min(gap, margin) : margin
            room = { left: area.x + off("left"), top: area.y + off("top"),
                     right: area.x + area.width - off("right"), bottom: area.y + area.height - off("bottom") }
            if (edge === "bottom")
                room.bottom = Math.min(room.bottom, at.y - gap)
            else if (edge === "top")
                room.top = Math.max(room.top, at.y + item.height + gap)
            else if (edge === "left")
                room.left = Math.max(room.left, at.x + item.width + gap)
            else
                room.right = Math.min(room.right, at.x - gap)
            popover.maxWidth = Math.max(80, room.right - room.left)
            popover.maxHeight = Math.max(80, room.bottom - room.top)
        } else {
            popover.maxWidth = 100000
            popover.maxHeight = 100000
        }
        // The size it is about to have, read after the room: width and
        // height are kept to it. Not width and height themselves: on Qt 6.8
        // a Popup.Window's size follows its implicit size only once its
        // window has been resized, after this (VM run 23: a card grown by
        // the text size was placed for its old height and covered its
        // widget - popoverFollowsTheTextSize).
        const w = Math.min(popover.implicitWidth, popover.maxWidth)
        const h = Math.min(popover.implicitHeight, popover.maxHeight)
        // In the coordinates of the popover's parent.
        const p = item.mapToItem(parent, 0, 0)
        let x, y
        if (edge === "left" || edge === "right") {
            x = edge === "left" ? p.x + item.width + gap : p.x - w - gap
            y = p.y + (item.height - h) / 2
        } else {
            x = p.x + (item.width - w) / 2
            y = edge === "top" ? p.y + item.height + gap : p.y - h - gap
        }
        // Kept in the room along the bar.
        if (room) {
            const origin = parent.mapToGlobal(0, 0)
            x = Math.max(room.left - origin.x, Math.min(x, room.right - w - origin.x))
            y = Math.max(room.top - origin.y, Math.min(y, room.bottom - h - origin.y))
        }
        popover.x = x
        popover.y = y
    }
    // Placed again while open: at once for a change of its own size or of
    // the text size, a moment later for a monitor that changed (the bars
    // are moved to it first).
    // `opened` is only true once the opening motion is done: a card whose
    // words took their lines during it became lower and hung above its bar.
    function placeAgain() {
        if ((popover.opened || (popover.visible && popover.opening)) && popover.anchorItem)
            Qt.callLater(popover.place)
    }
    function placeSoon() {
        if (popover.opened && popover.anchorItem)
            placeTimer.restart()
    }
    property Timer placeTimer: Timer {
        interval: 250
        onTriggered: popover.placeAgain()
    }
    onImplicitWidthChanged: placeAgain()
    onImplicitHeightChanged: placeAgain()
    // And when its window gave it its size (Qt 6.8, see place()).
    onWidthChanged: placeAgain()
    onHeightChanged: placeAgain()
    onAnchorItemChanged: {
        // Its widget went (its bar was taken away): nothing to stand by.
        if (!popover.anchorItem && popover.opened)
            popover.close()
    }
    property Connections textScaleWatch: Connections {
        target: Theme
        function onTextScaleChanged() { popover.placeAgain() }
    }
    property Connections screensWatch: Connections {
        target: Qt.application
        function onScreensChanged() { popover.keepToScreens(Qt.application.screens) }
    }
    // The monitors now there: its own gone - closed, the keyboard back
    // where it came from (as with Esc); still there - placed again.
    function keepToScreens(screens) {
        if (!popover.opened || popover.screenName === "")
            return
        for (let i = 0; i < screens.length; ++i) {
            if (screens[i].name === popover.screenName) {
                popover.placeSoon()
                return
            }
        }
        popover.followScreen(null)
        popover.close()
    }
    // Follows the size, place and scale of the monitor it is on (null:
    // none - after closing).
    property var followedScreen: null
    function followScreen(scr) {
        const next = scr || null
        const old = popover.followedScreen
        if (old === next)
            return
        const signals = ["widthChanged", "heightChanged", "virtualXChanged", "virtualYChanged", "devicePixelRatioChanged"]
        if (old) {
            for (const name of signals) {
                if (old[name])
                    old[name].disconnect(popover.placeSoon)
            }
        }
        popover.followedScreen = next
        if (next) {
            for (const name of signals) {
                if (next[name])
                    next[name].connect(popover.placeSoon)
            }
        }
    }
}
