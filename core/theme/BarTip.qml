// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls

// The name of what the pointer is on, for everything that sits on a bar:
// a light, almost solid card 8 px off the bar, centred on its parent. The
// first comes after a moment, the next ones at once while the pointer goes
// along the bar. In its own window: a bar has no room for it. Used like a
// ToolTip (`visible`, `text`); its text is always plain.
//
// Something that grows out of its bar (a dock's icons) says how far it
// reaches from its parent's side at the screen's edge with `reach`, and
// where its middle is with `middle` when that is not its parent's.
ToolTip {
    id: tip

    // The middle of what it names, along the bar, in the parent's coordinates.
    property real middle: !parent ? 0 : sideways ? parent.height / 2 : parent.width / 2
    // How far that reaches, from the parent's side at the screen's edge the
    // bar is on; the tip keeps clear of it (0: it stays within the bar).
    property real reach: 0

    // The bar it is on, and its edge: the outermost item with an edge, the
    // bar's root, which the core tells (as Popover).
    readonly property Item bar: {
        let found = null
        for (let a = parent; a; a = a.parent) {
            if (typeof a.edge === "string" && ["top", "bottom", "left", "right"].indexOf(a.edge) >= 0)
                found = a
        }
        return found
    }
    readonly property string edge: bar ? bar.edge : "bottom"
    readonly property bool sideways: edge === "left" || edge === "right"
    readonly property int gap: 8
    readonly property int room: 6 // around the card, for its shadow

    // How far the bar itself reaches from its screen edge: what it says
    // (`tipLine`, a dock whose window is taller than its shelf), else all of it.
    readonly property real line: !bar ? 0 : bar.tipLine > 0 ? bar.tipLine : sideways ? bar.width : bar.height
    // Where the parent is on its bar is asked anew each time it shows.
    property int asked: 0
    onAboutToShow: ++asked
    function off() {
        if (asked < 0 || !bar)
            return -height - gap + room
        const at = parent.mapFromItem(bar, 0, 0)
        if (edge === "top")
            return Math.max(at.y + line, reach) + gap - room
        if (edge === "left")
            return Math.max(at.x + line, reach) + gap - room
        return edge === "right" ? Math.min(at.x + bar.width - line, parent.width - reach) - gap - width + room
                                : Math.min(at.y + bar.height - line, parent.height - reach) - gap - height + room
    }
    // Centred on it, but on the screen: at a bar's end it stays 4 px in.
    function along() {
        const size = sideways ? height : width
        const centred = middle - size / 2
        if (asked < 0 || !bar)
            return centred
        const at = parent.mapFromItem(bar, 0, 0)
        const first = (sideways ? at.y : at.x) + 4 - room
        const last = first + (sideways ? bar.height : bar.width) - size - 2 * (4 - room)
        return Math.max(first, Math.min(last, centred))
    }
    x: !parent ? 0 : Math.round(sideways ? off() : along())
    y: !parent ? 0 : Math.round(sideways ? along() : off())

    delay: BarTipState.warm ? 0 : 300
    popupType: Popup.Window
    margins: -1 // it may leave the bar's window
    onOpened: BarTipState.shown()
    onClosed: BarTipState.gone()

    topInset: room
    bottomInset: room
    leftInset: room
    rightInset: room
    topPadding: 6 + room
    bottomPadding: 6 + room
    leftPadding: 12 + room
    rightPadding: 12 + room

    // Its window never takes the keyboard and draws no shadow of its own:
    // Windows' would go round the whole window, not the card.
    readonly property QtObject ownWindow: words.Window.window
    onOwnWindowChanged: {
        if (ownWindow && parent && ownWindow !== parent.Window.window)
            ownWindow.flags = Qt.ToolTip | Qt.FramelessWindowHint | Qt.NoDropShadowWindowHint
                              | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    }

    contentItem: Text {
        id: words
        opacity: BarTipState.menuUp ? 0 : 1
        text: tip.text
        textFormat: Text.PlainText
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(13 * Theme.textScale)
        font.weight: Font.Medium
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
    }
    // One line as long as it is; a very long one breaks.
    contentWidth: Math.min(Math.ceil(words.implicitWidth) + 1, 420)
    background: Item {
        opacity: BarTipState.menuUp ? 0 : 1
        Rectangle {
            visible: !Theme.highContrast
            anchors.fill: parent
            anchors.topMargin: 2
            anchors.bottomMargin: -3
            radius: card.radius
            color: Theme.colors.shadow
            opacity: 0.6
        }
        Rectangle {
            id: card
            objectName: "barTipCard"
            anchors.fill: parent
            radius: 10
            color: Theme.highContrast || Theme.reduceTransparency ? Theme.colors.card : Qt.alpha(Theme.colors.card, 0.95)
            // The shadow is enough on light glass; on dark it cannot be seen.
            border.width: Theme.darkGround || Theme.highContrast ? 1 : 0
            border.color: Theme.colors.surfaceBorder
        }
    }
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: BarTipState.warm ? 0 : Theme.motion.fast }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: 0 }
    }
}
