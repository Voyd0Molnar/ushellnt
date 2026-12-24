// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QColor>
#include <QString>

class QQuickWindow;

// One look from the first frame: a shell window (a panel, a card) is never
// shown white, grey or with an old frame before its QML draws. Its clear
// colour is the theme's background (a framed window) or transparent (a
// frameless card that draws its own), its title bar on Windows takes the
// theme's light/dark and colours, and it stays cloaked (DWM) until its
// first frame is on screen. Follows theme changes for as long as it lives.
namespace WindowLook {

// How long a window stays cloaked when no frame comes (a stuck scene graph).
inline constexpr int kCloakFallbackMs = 3000;

// What `window` clears to before (and around) its QML: the theme's
// "background" for a framed window, transparent for a frameless one.
QColor clearColour(bool framed);

// Call before the first show(): clear colour, title bar, cloak.
void prepare(QQuickWindow *window, bool framed);

// Kept hidden until its next frame is on screen: before showing a window
// again (a kept panel), so its old content never shows for a frame.
void cloakUntilFrame(QQuickWindow *window);

// Windows' own blur behind `window` (Theme::setBackdropApplier; the theme
// decides when, Theme::systemBackdrop): kind "popover" - a card that takes
// the keyboard - gets the transient material and Windows' round corners;
// on false, both are taken away again. Only Qt's own popup windows are
// given it: a bar (never active, so Windows would draw it solid) and a
// framed panel are left alone. Returns whether the window has it now.
// Public DWM attributes only (DWMWA_SYSTEMBACKDROP_TYPE, 22H2 and later;
// an older Windows refuses them without harm). Nothing elsewhere.
bool setBackdrop(QQuickWindow *window, const QString &kind, bool on);

} // namespace WindowLook
