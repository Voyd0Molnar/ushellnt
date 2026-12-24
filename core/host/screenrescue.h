// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QRect>
#include <QString>

// The last resort for a bar that ends up on no screen (Host::keepBarsOnScreen):
// monitors plugged and unplugged, a scale changed, a Remote Desktop session
// - Windows or Qt may leave a window where no screen is, and a bar nobody
// can see is a desktop without a taskbar. Normally each bar follows its
// screen (Host::syncSurfaces, Surface::resync); this only checks the result.
namespace ScreenRescue {

// How much of a bar must be on one screen for it to count as shown.
inline constexpr int kMinVisible = 8;

// Whether at least kMinVisible x kMinVisible pixels of `bar` are on one of
// `screens` (all in the same coordinates: Qt's device-independent ones).
bool onSomeScreen(const QRect &bar, const QList<QRect> &screens);

// Where a bar of `bar`'s size goes on `screen` along `edge` ("top",
// "bottom", "left", "right"; anything else: "bottom"): against that edge,
// its thickness kept, its length at most the screen's, centred along it.
QRect placedOn(const QRect &bar, const QRect &screen, const QString &edge);

} // namespace ScreenRescue
