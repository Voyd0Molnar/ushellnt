// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QStringList>

// Looks to share (ROADMAP 0.8): one preset as one file, with its picture.
//
// The file (.ushellpreset) is one JSON document - not a zip: one parser,
// nothing to unpack, so no file name inside it ever reaches the disk:
//
//   { "uShellNT": "preset", "version": 1,
//     "name": "Night glass", "author": "…", "description": "…",
//     "preset": { "name", "description", "parts": { "bars": {…}, "look": {…} } },
//     "colors": { "<name>": <scheme> or { "kdeColors": "<text>" } },  its own scheme, if any
//     "needs": ["ushellnt.dock", "ushellnt.theme.gloss", …],          plugins it uses
//     "picture": "<PNG, base64>" }                                    optional
//
// What must not travel is left out on export and again on import, and
// both say what was: anything under a key that looks like a secret,
// commands (a script widget's "command"), addresses (a calendar's secret
// .ics link) and paths on this computer. The picture is the shell's own
// bars (grabBars), shown to the user before it goes into the file.
//
// Import checks before it writes anything: at most kMaxFile bytes, the
// format and version, only the keys above (and only a preset's own parts
// and keys), a name, a PNG picture of sensible size. It then saves the
// preset among the user's (<config>/presets/<id>.json, its picture next
// to it as <id>.png, its colour scheme in <config>/colors) - it does not
// apply it, and installs no plugin: the ones it needs that are missing
// are reported.
namespace PresetShare {

constexpr qint64 kMaxFile = 8 * 1024 * 1024;
constexpr int kMaxPictureSide = 4096;

struct Result {
    QString error;        // empty when done
    QString id;           // import: the preset's id among the user's
    QString name;         // import: its name
    QStringList leftOut;  // what was left out, for the user ("ushellnt.widget.script: command")
    QStringList needs;    // import: the plugins it uses (the caller reports the missing ones)
};

// Writes preset `id` to `path`. `picture`: a PNG made by grabBars() in the
// state folder (empty: none); `author`: shown with it (may be empty).
Result exportTo(const QString &id, const QString &path, const QString &picture, const QString &author);
// Reads `path` and saves the preset in it among the user's.
Result importFrom(const QString &path);

// The bars on the main screen, one under the other, at most 1600 pixels
// wide; null when no bar is shown.
QImage grabBars();
// grabBars() saved in the state folder, a new file name each time (older
// ones removed); empty when there is no picture.
QString saveBarsPicture();
// Whether `path` is a picture saveBarsPicture() made.
bool isOwnPicture(const QString &path);

// The parts of a preset with what must not travel left out (`leftOut`
// says what); public for the tests.
QJsonObject cleaned(const QJsonObject &parts, QStringList *leftOut);
// The plugins a preset's parts use: bars, widgets, the theme.
QStringList pluginsOf(const QJsonObject &parts);
// The picture file of the user's preset `id`, or empty.
QString pictureOf(const QString &id);

} // namespace PresetShare
