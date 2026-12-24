// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <memory>

class QTemporaryDir;
namespace Archive { struct Progress; }

// Plugins the user adds and takes away (ROADMAP 0.8, the plugin index):
// from a folder or an archive on this computer into the user's plugin
// folder, and out of it again. Nothing is downloaded - there is no online
// index (the shell goes nowhere online, and the Store's policy 10.2.2 limits
// code fetched at run time); a plugin is a set of files the user has.
//
// Both the plugin index panel (PluginIndex) and the console client use it:
//
//   ushellnt install <folder or archive> [--yes]
//       what the plugin is and what it asks to do, in words; then, once
//       the user says yes, copied into the user's plugin folder. A plugin
//       of the user's with the same id is replaced (and kept, see remove).
//   ushellnt remove <id> [--yes]
//       the user's plugin moved out of the way, into
//       <plugins>/.removed/<id> - `ushellnt install` of that folder, or the
//       panel's "Put back", brings it back. Plugins that come with the
//       shell are never removed.
//
// A running shell is told (`msg plugins rescan`) and picks the change up
// at once: widgets, panels, cards and themes; providers at its next start.
namespace PluginInstall {

// The user's plugin folder: <data>/plugins, portable mode included - where
// the shell looks (after the folders given for development) and installs.
QString userPluginDir();
// Ids in ushellnt.* belong to the plugins that come with the shell: a
// plugin in the user's folder may not take one (it would stand in for an
// official plugin and be shown as one).
bool reserved(const QString &id);
// Why such a plugin is not loaded, for the index and the log.
QString reservedReason();

// What a folder or archive would install.
struct Offer
{
    QString given;       // the folder or archive, as picked
    QString folder;      // the plugin's folder (inside `unpacked` for an archive)
    QString id, name, kind, version, description;
    QJsonObject permissions; // the manifest's
    QStringList problems;    // not installed while there are any
    QStringList warnings;
    QStringList asks;        // what it asks to do, in words, one per line
    QString replaces;        // the folder of the user's plugin it replaces, or ""
    std::shared_ptr<QTemporaryDir> unpacked;
    bool ok() const { return problems.isEmpty(); }
};

// Reads `path`: a plugin folder (with plugin.json), a folder with exactly
// one plugin folder in it, or an archive (.zip, .tar, .tar.gz, ...) of
// either. Checked as `ushellnt check` checks (Scaffold::check), plus: an id
// of its own (not ushellnt.*), no links, only files on this computer.
// Runs on any thread: the plugin index calls it on InstallJob's worker
// (an archive can take minutes to unpack); with `progress` it counts and
// stops when asked (a problem: Archive::cancelledText()).
Offer inspect(const QString &path, const QString &userDir, Archive::Progress *progress = nullptr);
// Copies an offer that is ok() into <userDir>/<id>; the user's plugin of
// that id it replaces is kept as a removed one. False with why.
bool install(const Offer &offer, const QString &userDir, QString *error);
// The folder in `userDir` that holds plugin `id` (by its manifest, else by
// the folder's name), or "".
QString folderOf(const QString &id, const QString &userDir);
// Moves the user's plugin `id` to <userDir>/.removed/<id> (an older one
// kept there goes). False with why: not one of the user's, or in use (a
// provider's program runs: Windows does not let its files go).
bool remove(const QString &id, const QString &userDir, QString *error);
// The removed plugin `id` back where it was. False with why.
bool restore(const QString &id, const QString &userDir, QString *error);
// The ids kept in <userDir>/.removed.
QStringList removed(const QString &userDir);

// The console client: true when `command` (the first argument) is
// answered here, and the run; args[0] is the command. Exit code 0 done,
// 1 not (or the user said no).
bool handles(const QString &command);
int run(const QStringList &args);

} // namespace PluginInstall
