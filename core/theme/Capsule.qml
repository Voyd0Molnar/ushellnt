// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// A small rounded background for a widget's content, e.g. a badge or a
// pressed state. Fully rounded unless a radius is given.
Rectangle {
    property bool active: false
    radius: Math.min(width, height) / 2
    color: active ? Theme.colors.accent : Theme.colors.highlight
    opacity: active ? 1 : 0.6

    Behavior on color { ColorAnimation { duration: Theme.motion.fast } }
}
