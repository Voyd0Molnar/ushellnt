// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>

class QScreen;
class Surface;

// `ushellnt msg geometry`: where the shell's things are on the screens, as
// one line of JSON - for tools/winvm/touch-tour.ps1, which taps them with
// tools/winvm/touch, and for a report about a bar in the wrong place. It
// only reads: nothing is shown, moved or changed.
//
//   { "screens": [{ "name", "rect", "physical", "dpr", "primary" }],
//     "bars":    [{ "bar", "plugin", "screen", "rect", "physical",
//                   "items": [{ "name", "rect", "physical", "visible" }] }],
//     "windows": [{ "kind", "name", "rect", "physical",
//                   "items": [{ "name", "rect", "physical", "visible" }] }] }
//
// "bar" is the bar's number as `ushellnt msg widgets` gives it (one bar on
// every screen it shows on: one entry each). A bar's "items" are the
// things a finger or a pointer aims at: widget tiles ("tile:<instance>"),
// app buttons ("app:<appId>", "launcher:<id>", "startButton"), tray icons
// ("tray:<iconId>", "trayMore"), workspaces ("workspace:<id>"), the »
// ("more:<slot>") and edit mode's + ("add:<slot>"). "windows" are the
// shell's other visible windows - popovers, menus, tooltips, panels - with
// their named items: "name" is the popup's or the window's objectName,
// "kind" its class.
//
// "rect" is [x, y, width, height] in Qt's logical pixels; "physical" the
// same in the screen's own pixels, as SendInput and touch injection take
// them (Qt keeps a screen's top-left corner the same in both, and scales
// from there by the screen's devicePixelRatio).
namespace GeometryDump {

QJsonObject json(const QList<Surface *> &bars);

// For the tests: a logical rect on `screen` in its physical pixels.
QRectF toPhysical(const QRectF &logical, const QScreen *screen);

// The item-name prefixes "items" lists (exact names: no trailing ':').
bool isAimedAt(const QString &objectName);

} // namespace GeometryDump
