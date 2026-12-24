// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QVariantList>

// Presets made of parts (ROADMAP 0.5): a whole desktop in one choice, or
// one part of it - "the bars from Taskbar, the look from Gloss".
//
// A preset is a JSON file (sdk/schema/preset.schema.json): a name, a
// description and any of its parts -
//   bars   the layout's "surfaces" and "replaceTaskbar"
//   look   "theme", "colors", "accent", "glassColour", "glassTint", "fonts"
//   shortcuts  the user's own keys: the layout's "shortcuts" ({ "<id>": "<keys>" },
//          core/host/shortcuts.h); the older top-level "paletteKey" and
//          "controlCenterKey" go when a preset's keys come in
// The built-in ones are in core/host/presets; the user's in <config>/presets
// (a file there with a built-in one's name replaces it).
//
// Applying parts of a preset sets those parts' keys in the layout (a key
// the part leaves out goes back to its default) and records where the part
// came from in the layout's "presets" ({ "bars": "taskbar", "look": "gloss" }).
// provenance() says, for every key of those parts, which preset it comes
// from and whether the user changed it since.
namespace Presets {

QStringList parts();                      // "bars", "look", "shortcuts"
// The name people read, in the shell's language; `id` when it has none.
QString nameOf(const QJsonObject &preset, const QString &id);
QStringList keysOf(const QString &part);  // the layout keys of a part
QString partOf(const QString &key);       // the part a layout key belongs to, or empty

// Every preset: [{ id, name, description, parts: ["bars", ...], builtIn,
// author, picture }], by name; author and picture (a file URL) only for
// one that came shared (PresetShare), else "".
QVariantList list();
// One preset's JSON; empty when there is none called `id`.
QJsonObject find(const QString &id);

// The layout values that applying `parts` (empty: every part it has) of
// preset `id` gives, "presets" included; null values remove a key. Empty
// when the preset or the parts are unknown. The shortcuts part is left out
// while the administrator's policy sets the keys, and keys the shell would
// refuse (Windows' own, AltGr's, another of the shell's) are left out of
// it; `notes` gets a line, in English, for each.
QJsonObject valuesFor(const QString &id, const QStringList &parts, const QJsonObject &layout,
                      QStringList *notes = nullptr);
// The layout's current values for the same keys (null where absent): what
// puts it back.
QJsonObject currentValues(const QJsonObject &values, const QJsonObject &layout);
// Safe apply's Back: the keys of `before` whose value is still `applied`
// (as the layout kept them) put back as one undo step; a key the user
// changed meanwhile stays as they left it. False when nothing went back.
bool putBack(const QJsonObject &before, const QJsonObject &applied);

// [{ part, key, preset, presetName, changed }] for every key of every part
// the layout took from a preset.
QVariantList provenance(const QJsonObject &layout);
// The value `key` has in the preset its part came from (null: none / default).
QJsonValue presetValue(const QJsonObject &layout, const QString &key);

// Applies `parts` of preset `id` to the shell's layout as one undo step,
// on trial (safe apply: it goes back unless kept) when `trial` is set.
// False, with why, when it cannot.
// `note`: what was left out (valuesFor's notes), "" when nothing.
bool apply(const QString &id, const QStringList &parts, bool trial, QString *error = nullptr, QString *note = nullptr);
// Puts one setting back to the value its preset gives it.
bool reset(const QString &key);

// Saves `parts` (empty: bars and look, and the keys when the user changed
// any) of the desktop as it is now as a preset of the user's, called
// `name`; its id (from the name, made unique) or empty with why. The layout
// then says those parts come from it.
QString save(const QString &name, const QStringList &parts, QString *error = nullptr);

// The user's own keys as the shortcuts part holds them: the layout's
// "shortcuts" with the older top-level keys folded in.
QJsonObject ownShortcuts(const QJsonObject &layout);
// `wanted` ({ "<id>": "<keys>" }) without what the shell would refuse with
// the rest of `layout` (Shortcuts::refuse: not a key, Windows' own, AltGr,
// taken by another of the shell's keys or a scratchpad's,
// or an id that is not one the user changes); `refused` gets
// "<id> <keys>: <refusal> (<detail>)" for each left out.
QJsonObject checkShortcuts(const QJsonObject &wanted, const QJsonObject &layout, QStringList *refused = nullptr);

} // namespace Presets
