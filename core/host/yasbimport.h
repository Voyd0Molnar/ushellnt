// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QVariantList>

// Import of a YASB configuration (ROADMAP, Later): the bars of YASB, an
// open-source status bar for Windows, become ours - its config.yaml read,
// each bar a bar of ours on the same edge and screens, its widgets mapped
// to ours in the same order (left, center, right → start, center, end),
// with the obvious options (a clock's 12 h or 24 h and seconds, a weather
// widget's place and units). The bar's background and text colour come
// from styles.css when they are plain colours.
//
// What has no counterpart is listed, never imitated: custom widgets and
// every command in the file (a widget's callbacks, komorebi's or whkd's
// start commands) are not imported and never run, an API key is not taken.
// Nothing goes online.
//
// The bars replace ours as one step on trial (safe apply): "Keep" or they
// go back by themselves. The rest of the layout (theme, presets, the
// user's own settings) stays as it is.
//
// The reader understands the YAML a YASB config is written in: block
// mappings and sequences, flow [ ] and { }, plain and quoted scalars,
// comments, block scalars | and >. Anchors, aliases, tags and several
// documents in one file are refused with the line that has them.
namespace YasbImport {

// The YAML subset as JSON; an undefined value and `error` ("line 12: …")
// when it is not readable.
QJsonValue parseYaml(const QByteArray &text, QString *error = nullptr);

// One YASB widget and what became of it: { name, type, plugin, note,
// mapped }. `plugin` is ours ("" when unmapped); `note` says why or how
// ("12-hour clock", "a custom widget: not imported, its commands not run").
struct Result
{
    QJsonArray surfaces;   // the layout's "surfaces"
    QJsonObject scheme;    // a colour scheme from styles.css, or empty
    QVariantList widgets;  // in the order they appear, bar by bar
    QStringList notes;     // about the bars themselves (a bar left out, …)
    int mappedCount() const;
    int unmappedCount() const;
    // For `ushellnt msg`: "mapped: …", "no counterpart: …", notes.
    QStringList summary() const;
};

// `config` is the parsed config.yaml, `css` the text of styles.css (may be
// empty). False with why when it has no bars of its own.
bool convert(const QJsonObject &config, const QByteArray &css, Result *out, QString *error = nullptr);

// Reads `path` (config.yaml; styles.css beside it when there) and makes its
// bars ours, on trial when `trial`. False with why.
bool importFile(const QString &path, bool trial, Result *out, QString *error = nullptr);

// Where YASB keeps its configuration: %USERPROFILE%\.config\yasb (or
// YASB_CONFIG_HOME).
QString defaultFolder();

} // namespace YasbImport
