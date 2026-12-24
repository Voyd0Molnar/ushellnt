// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT.Theme

// The keyboard's ring round a hand-made control (a Rectangle that takes
// Tab): the theme's focus colour and width, a little outside the control,
// shown only while the keyboard is on it. The controls of QtQuick.Controls
// draw their own.
//
//   Rectangle {
//       activeFocusOnTab: true
//       FocusRing {}
//   }
// `shown` defaults to the parent's activeFocus; `radius` follows the
// parent's when it has one.
Rectangle {
    id: ring
    property bool shown: parent !== null && parent.activeFocus === true
    objectName: "focusRing"
    visible: shown
    anchors.fill: parent
    anchors.margins: -2
    radius: parent && parent.radius !== undefined ? parent.radius + 2 : Theme.metrics.radiusSmall
    color: "transparent"
    border.width: Theme.metrics.focusWidth || 2
    border.color: Theme.colors.focus || Theme.colors.accent
    z: 30
    Accessible.ignored: true
}
