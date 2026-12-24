// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// KDE Plasma colour schemes (the .colors files of System Settings >
// Colours, ~/.local/share/color-schemes) turned into our colour schemes
// (sdk/schema/colors.schema.json), so any Plasma scheme dresses the shell.
//
// A Plasma scheme has one palette, light or dark; the mode follows its
// window background. Mapping: Window background → background and (85 %)
// the glass surface, View background → card, Window text → text, inactive
// text → textSecondary (brought up to 3:1 when a scheme dims it further),
// Selection background → accent, negative / positive
// / neutral text → error / success / warning.
namespace KdeColors {
// The scheme from the text of a .colors file; empty and *error set when it
// has no window colours.
QJsonObject toScheme(const QByteArray &colorsFile, const QString &fallbackName, QString *error = nullptr);
QJsonObject fromFile(const QString &path, QString *error = nullptr);
// Where Plasma keeps schemes on this system (empty on Windows).
QStringList searchDirs();
}
