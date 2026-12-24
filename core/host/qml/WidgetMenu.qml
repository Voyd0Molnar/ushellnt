// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT.Theme

// The right click of a widget without a menu of its own
// (docs/design/2026-12/12b-widget-menu-after-review.svg, 2026-12-24): what
// the widget itself offers (`actions`, its menuActions()), then the entries
// every widget has, which WidgetSlot adds (addBarEntries). One is made for
// each opening; it is gone a second after it closed.
Menu {
    id: menu
    objectName: "widgetMenu"
    popupType: Popup.Window

    // [{ text, run, enabled }] - `enabled` may be left out.
    property var actions: []

    // A tip under the pointer would lie half under the menu.
    onAboutToShow: BarTipState.menuUp = true
    onAboutToHide: BarTipState.menuUp = false
    Component.onDestruction: if (visible) BarTipState.menuUp = false
    onClosed: destroy(1000)

    Instantiator {
        // By number: a list of objects loses their functions on the way.
        model: menu.actions.length
        delegate: MenuItem {
            required property int index
            readonly property var offer: menu.actions[index]
            objectName: "widgetAction:" + index
            text: offer.text
            enabled: offer.enabled !== false
            onTriggered: offer.run()
        }
        onObjectAdded: (index, object) => menu.insertItem(index, object)
        onObjectRemoved: (index, object) => menu.removeItem(object)
    }

    // From the keyboard: beside `item`, clear of the bar, where there is room
    // on its monitor; placed again when its size is known (as the clock's).
    function showBeside(item, vertical) {
        const at = () => {
            const near = Qt.point(vertical ? item.width : 0, vertical ? 0 : item.height)
            const p = item.mapToGlobal(0, 0)
            const area = Theme.screenArea(Qt.point(p.x + item.width / 2, p.y + item.height / 2))
            if (!area || area.width <= 0 || area.height <= 0 || menu.width <= 0 || menu.height <= 0)
                return near
            if (vertical)
                return p.x + item.width + menu.width <= area.x + area.width + 0.5 ? near : Qt.point(-menu.width, 0)
            return p.y + item.height + menu.height <= area.y + area.height + 0.5 ? near : Qt.point(0, -menu.height)
        }
        const again = () => {
            if (!menu || !menu.visible)
                return
            const to = at()
            menu.x = to.x
            menu.y = to.y
        }
        const first = at()
        menu.popup(item, first.x, first.y)
        menu.widthChanged.connect(again)
        menu.heightChanged.connect(again)
        Qt.callLater(again)
    }
}
