// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls

// The slim scroll indicator a scrolling card or panel shows - the same as
// a Popover's: 3 px, the secondary text colour, brighter while it moves.
//   Flickable { ScrollIndicator.vertical: ScrollHint {} }
// (a ListView or a Flickable; a ScrollView keeps its own ScrollBar).
ScrollIndicator {
    id: hint
    padding: 2
    contentItem: Rectangle {
        implicitWidth: 3
        implicitHeight: 24
        radius: width / 2
        color: Theme.colors.textSecondary
        opacity: hint.active ? 0.8 : 0.35
        Behavior on opacity { NumberAnimation { duration: Theme.motion.fast } }
    }
}
