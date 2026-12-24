// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

pragma Singleton
import QtQuick

// Whether a bar's tip shows now or did a moment ago: the next one then
// comes at once (BarTip).
QtObject {
    id: state
    property bool warm: false
    // A widget's right-click menu is open: no tip shows meanwhile, both
    // stand in the same place.
    property bool menuUp: false
    property Timer cool: Timer {
        interval: 350
        onTriggered: state.warm = false
    }
    function shown() {
        cool.stop()
        warm = true
    }
    function gone() { cool.restart() }
}
