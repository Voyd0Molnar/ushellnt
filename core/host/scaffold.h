// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QStringList>

// Plugin scaffolding (ROADMAP 0.5): what `ushellnt new` and `ushellnt
// check` do, in the console client (ushellnt-msg / ushellnt.com), without
// the running shell - so it works from the Store package, which offers
// `ushellnt` on the command line and nothing else to plugin authors.
//
//   ushellnt new <kind> <id> [--name <text>] [--into <folder>] [--license <spdx>]
//       a new plugin from the templates in tools/templates (CC0-1.0,
//       embedded in the program): widget, panel, card, theme or provider.
//       Into the user's plugin folder - where the shell looks at its next
//       start - unless --into names another folder; the plugin goes into
//       <folder>/<id>. Refuses a folder that exists and is not empty, and
//       ids in ushellnt.* (official plugins; --official allows it).
//   ushellnt check [<folder>]
//       the manifest there (the current folder by default), checked as the
//       shell reads it plus what the schema adds that the shell does not
//       need to load it; problems and warnings, each on a line.
//   ushellnt dev <folder> | ushellnt dev off | ushellnt dev
//       the folder checked as above, then loaded into the running shell for
//       this session and loaded again after every save (devmode.h): the
//       shell's own `msg dev`. off ends it; alone: what is being tried.
//
// Exit codes: 0 done (check: no problem; warnings are fine), 1 not.
namespace Scaffold {

// True when `command` (the first argument) is answered here.
bool handles(const QString &command);
// Runs `ushellnt new …`, `ushellnt check …` or `ushellnt dev …`; args[0]
// is the command.
int run(const QStringList &args);

// The kinds there are templates of, sorted.
QStringList kinds();
// The user's plugin folder: <data>/plugins, as the shell's
// defaultPluginRoots() (main.cpp) has it, portable mode included.
QString userPluginDir();
// A path as the user can open it: in the Store package Windows keeps what
// the program writes under %APPDATA% in the package's own copy, where an
// editor (outside the package) finds it. Native separators.
QString onDisk(const QString &path);
// What a template's text becomes for a plugin: every placeholder filled
// in. `fileName` decides the escaping of @NAME@ (JSON and QML strings).
QString fill(QString text, const QString &fileName, const QString &id, const QString &name,
             const QString &license);
// The placeholders' values for an id: the name when none is given, the C++
// type and the library name.
QString nameFor(const QString &id);
QString typeFor(const QString &id);
QString libraryFor(const QString &id);

// The checks of `ushellnt check`, for tests: problems (the shell would
// not load it, or the schema refuses it) and warnings.
struct Report
{
    QStringList problems;
    QStringList warnings;
    QStringList asks; // the permissions in words, one per line
};
Report check(const QString &folder);

} // namespace Scaffold
