// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// Keeps the keyboard's item in view inside a scrolling area of a panel
// (what a Popover does for its card): wherever Tab or the arrows take the
// keyboard, the area scrolls to show it; PageUp/PageDown page through it.
//
//   ScrollView {
//       id: area
//       Keys.onPressed: (event) => inView.pageKey(event)
//       FocusInView { id: inView; flickable: area.contentItem }
//       ...
//   }
// `flickable`: the Flickable that scrolls (a ScrollView's contentItem, a
// ListView, a Flickable). Draws nothing.
Item {
    id: inView
    visible: false
    width: 0
    height: 0

    property Flickable flickable: null
    // Room kept around the shown item.
    property real pad: 6

    readonly property bool scrolls: inView.flickable !== null
                                    && inView.flickable.contentHeight > inView.flickable.height + 0.5
    readonly property Item focusedItem: Window.activeFocusItem
    onFocusedItemChanged: inView.show(inView.focusedItem)

    Connections {
        target: inView.flickable
        function onHeightChanged() { inView.show(inView.focusedItem) }
    }

    // Scrolls `item` into view; nothing when the area does not scroll or
    // the item is not in it.
    function show(item) {
        const f = inView.flickable
        if (!item || !f || !inView.scrolls)
            return
        let inside = false
        for (let p = item; p; p = p.parent) {
            if (p === f.contentItem) {
                inside = true
                break
            }
        }
        if (!inside)
            return
        const at = item.mapToItem(f.contentItem, 0, 0)
        const bottom = f.contentHeight - f.height
        // Taller than the area - the list itself with the keyboard, before a
        // row of it has it: in view already, whichever part shows. Run to
        // its end, the Control Center opened with its first cards gone.
        if (item.height > f.height && at.y < f.contentY + f.height && at.y + item.height > f.contentY)
            return
        if (at.y < f.contentY)
            f.contentY = Math.max(0, at.y - inView.pad)
        else if (at.y + item.height > f.contentY + f.height)
            f.contentY = Math.max(0, Math.min(bottom, at.y + item.height - f.height + inView.pad))
    }

    // For a Keys.onPressed of the area (or an item around it): PageUp,
    // PageDown, and Ctrl+Home/Ctrl+End page; other keys pass on.
    function pageKey(event) {
        const f = inView.flickable
        if (!f || !inView.scrolls)
            return
        const page = Math.max(20, f.height * 0.9)
        const bottom = f.contentHeight - f.height
        if (event.key === Qt.Key_PageDown)
            f.contentY = Math.min(bottom, f.contentY + page)
        else if (event.key === Qt.Key_PageUp)
            f.contentY = Math.max(0, f.contentY - page)
        else if (event.key === Qt.Key_End && (event.modifiers & Qt.ControlModifier))
            f.contentY = bottom
        else if (event.key === Qt.Key_Home && (event.modifiers & Qt.ControlModifier))
            f.contentY = 0
        else
            return
        event.accepted = true
    }
}
