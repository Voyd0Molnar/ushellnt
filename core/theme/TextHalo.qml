// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Effects

// A soft halo behind a bar's text over a busy backdrop (Gloss): the opposite
// of the text's colour, blurred, with no offset - light text gets a dark
// halo, dark text a light one. Used as a layer effect, and only while it is
// wanted, so it costs nothing otherwise:
//
//   WidgetSlot { layer.enabled: glass.textGlow > 0
//                layer.effect: TextHalo { strength: glass.textGlow } }
//
// One blur pass over the slot, done again only when the slot changes (a
// clock's minute): no timer of its own, nothing on the menus (they are
// windows of their own).
MultiEffect {
    // 0 .. 1 (GlassSurface.textGlow).
    property real strength: 1

    autoPaddingEnabled: true
    shadowEnabled: strength > 0
    shadowBlur: 0.45
    shadowHorizontalOffset: 0
    shadowVerticalOffset: 0
    shadowScale: 1.02
    shadowColor: Theme.darkGround ? "black" : "white"
    shadowOpacity: Math.min(1, Math.max(0, strength)) * (Theme.darkGround ? 0.7 : 0.85)
}
