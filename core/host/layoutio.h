// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// Lock layout, import and export (ROADMAP 0.5).
//
// Export writes the layout as one file to keep or to share: the layout
// plus what it refers to that lives only on this computer - its own colour
// scheme (JSON or a KDE .colors) and its own presets. What must not leave
// this computer is left out of all of them, as from a shared preset
// (Redact: secrets, commands, addresses such as a calendar's secret .ics
// link, paths on this computer), and the export says what was:
//
//   { "uShellNT": "layout", "version": 1, "layout": { ... },
//     "colors": { "<name>": <scheme or { "kdeColors": "<text>" }> },
//     "presets": { "<id>": <preset> } }
//
// Import takes such a file, or a plain layout.json: the colour schemes and
// presets go to <config>/colors and <config>/presets (a name already used
// with other content gets "-2", "-3" …), then the layout replaces the
// current one as one undo step, on trial (safe apply). Themes are plugins:
// they travel as their folder.
//
// Lock: the layout's "locked": true. The bars' edit mode, presets and the
// layout's edits from the panels are refused until it is unlocked.
namespace LayoutIO {

// Writes the export to `path`; false with why. `leftOut` gets what was
// left out ("ushellnt.widget.clock: calendars (an address)").
bool exportTo(const QString &path, QString *error = nullptr, QStringList *leftOut = nullptr);
// Reads `path` and makes it the layout (on trial when `trial`); false with why.
// Commands, paths, addresses and secrets in the file are left out (as an
// export leaves them out; `leftOut` names each), and so is "kiosk".
bool importFrom(const QString &path, bool trial, QString *error = nullptr, QStringList *leftOut = nullptr);

// Sets the layout's top-level keys in `values` (null removes one) as one
// undo step; on trial as `description` when `trial`. The other keys stay.
// False with why when the layout cannot be changed; true also when nothing
// changed. (An import from another bar, such as YasbImport, lands here.)
bool apply(const QJsonObject &values, const QString &description, bool trial, QString *error = nullptr);
// Writes a colour scheme to <config>/colors under `name`, or "<name>-2" …
// when another scheme has that name; answers the name it got, or "" when
// it could not be written.
QString addColors(const QString &name, const QByteArray &content, const QString &ext = QStringLiteral(".json"));

bool locked();
// Locks or unlocks; false when the layout cannot be changed at all.
bool setLocked(bool locked);

} // namespace LayoutIO
